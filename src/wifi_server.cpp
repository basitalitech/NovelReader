#include "wifi_server.hpp"
#include "reader.hpp"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <sys/stat.h>
#include <thread>

#ifdef __vita__
#include <psp2/net/net.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

namespace reader
{
    namespace wifi
    {
        namespace
        {
            constexpr std::size_t max_header_bytes = 16 * 1024;
            constexpr std::size_t max_part_header_bytes = 4 * 1024;
            constexpr std::size_t io_chunk_bytes = 16 * 1024;

            std::string to_lower_ascii(std::string s)
            {
                for (auto &c : s)
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                return s;
            }

            std::string trim_ascii(const std::string &s)
            {
                std::size_t b = 0, e = s.size();
                while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n'))
                    ++b;
                while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n'))
                    --e;
                return s.substr(b, e - b);
            }

            std::string json_escape(const std::string &in)
            {
                std::string out;
                out.reserve(in.size() + 8);
                for (unsigned char c : in)
                {
                    if (c == '"')
                        out += "\\\"";
                    else if (c == '\\')
                        out += "\\\\";
                    else if (c == '\n')
                        out += "\\n";
                    else if (c == '\r')
                        out += "\\r";
                    else if (c == '\t')
                        out += "\\t";
                    else if (c < 0x20)
                        out += ' ';
                    else
                        out.push_back(static_cast<char>(c));
                }
                return out;
            }

            bool file_exists(const std::string &path)
            {
                struct stat st{};
                return stat(path.c_str(), &st) == 0;
            }

            std::string unique_destination(const std::string &books_dir, const std::string &filename, std::string &final_name)
            {
                const auto base_path = books_dir + '/' + filename;
                if (!file_exists(base_path))
                {
                    final_name = filename;
                    return base_path;
                }
                const auto dot = filename.find_last_of('.');
                const std::string stem = dot == std::string::npos ? filename : filename.substr(0, dot);
                const std::string ext = dot == std::string::npos ? "" : filename.substr(dot);
                for (unsigned n = 2; n < 10000; ++n)
                {
                    const std::string candidate = stem + " (" + std::to_string(n) + ")" + ext;
                    const std::string candidate_path = books_dir + '/' + candidate;
                    if (!file_exists(candidate_path))
                    {
                        final_name = candidate;
                        return candidate_path;
                    }
                }
                final_name.clear();
                return {};
            }

            // Platform socket helpers
            using SocketHandle = int;
            constexpr SocketHandle invalid_socket = -1;

            void close_socket(SocketHandle s)
            {
                if (s < 0)
                    return;
#ifdef __vita__
                sceNetSocketClose(s);
#else
                ::close(s);
#endif
            }

            void abort_socket(SocketHandle s)
            {
                if (s < 0)
                    return;
#ifdef __vita__
                sceNetSocketAbort(s, SCE_NET_SOCKET_ABORT_FLAG_RCV_PRESERVATION);
#else
                ::shutdown(s, SHUT_RDWR);
#endif
            }

            void set_timeouts(SocketHandle s, int recv_ms, int send_ms)
            {
#ifdef __vita__
                const int r_us = recv_ms * 1000;
                const int s_us = send_ms * 1000;
                sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &r_us, sizeof(r_us));
                sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDTIMEO, &s_us, sizeof(s_us));
#else
                struct timeval r_tv{};
                r_tv.tv_sec = recv_ms / 1000;
                r_tv.tv_usec = (recv_ms % 1000) * 1000;
                ::setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &r_tv, sizeof(r_tv));
                struct timeval s_tv{};
                s_tv.tv_sec = send_ms / 1000;
                s_tv.tv_usec = (send_ms % 1000) * 1000;
                ::setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &s_tv, sizeof(s_tv));
#endif
            }

            int sock_recv(SocketHandle s, void *buf, std::size_t len)
            {
#ifdef __vita__
                return sceNetRecv(s, buf, static_cast<unsigned int>(len), 0);
#else
                return static_cast<int>(::recv(s, buf, len, 0));
#endif
            }

            bool send_all(SocketHandle s, const char *data, std::size_t len)
            {
                std::size_t sent = 0;
                while (sent < len)
                {
#ifdef __vita__
                    const int n = sceNetSend(s, data + sent, static_cast<unsigned int>(len - sent), 0);
#else
                    const int n = static_cast<int>(::send(s, data + sent, len - sent, MSG_NOSIGNAL));
#endif
                    if (n <= 0)
                        return false;
                    sent += static_cast<std::size_t>(n);
                }
                return true;
            }

            void send_response(SocketHandle s, int code, const char *status_text,
                               const char *content_type, const std::string &body)
            {
                std::ostringstream hdr;
                hdr << "HTTP/1.1 " << code << ' ' << status_text << "\r\n"
                    << "Content-Type: " << content_type << "\r\n"
                    << "Content-Length: " << body.size() << "\r\n"
                    << "Connection: close\r\n"
                    << "Cache-Control: no-store\r\n\r\n";
                const auto header_str = hdr.str();
                send_all(s, header_str.data(), header_str.size());
                if (!body.empty())
                    send_all(s, body.data(), body.size());
            }

            std::string extract_param(const std::string &header_val, const std::string &key)
            {
                const auto lower = to_lower_ascii(header_val);
                const auto needle = to_lower_ascii(key) + "=";
                std::size_t pos = lower.find(needle);
                while (pos != std::string::npos)
                {
                    if (pos == 0 || lower[pos - 1] == ';' || lower[pos - 1] == ' ' || lower[pos - 1] == '\t')
                        break;
                    pos = lower.find(needle, pos + 1);
                }
                if (pos == std::string::npos)
                    return {};
                pos += needle.size();
                if (pos >= header_val.size())
                    return {};
                if (header_val[pos] == '"')
                {
                    ++pos;
                    std::string out;
                    while (pos < header_val.size() && header_val[pos] != '"')
                    {
                        if (header_val[pos] == '\\' && pos + 1 < header_val.size())
                            ++pos;
                        out.push_back(header_val[pos++]);
                    }
                    return out;
                }
                const auto end = header_val.find_first_of("; \t\r\n", pos);
                return header_val.substr(pos, end == std::string::npos ? end : end - pos);
            }

            bool validate_uploaded_book(const std::string &tmp_path, const std::string &final_name, std::string &error)
            {
                if (reader::is_epub_book(final_name))
                {
                    reader::Publication pub;
                    if (!reader::open_publication(tmp_path, pub, error))
                        return false;
                    return true;
                }
                if (reader::is_text_book(final_name))
                {
                    reader::Book book;
                    if (!reader::load_book(tmp_path, book, error))
                        return false;
                    return true;
                }
                error = "Unsupported file format. Only .epub and .txt files are accepted.";
                return false;
            }

            const char *uploader_html()
            {
                return R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>NovelReader Wi-Fi Upload</title>
<style>
:root{--bg:#16141f;--surface:#1f1b2b;--border:#4c3e63;--accent:#b47def;--text:#f5f2f8;--muted:#c0b8cd;--ok:#6ee7b7;--err:#f87171}
*{box-sizing:border-box}
body{margin:0;font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif;background:var(--bg);color:var(--text);min-height:100vh;display:flex;justify-content:center;padding:24px 16px}
.wrap{width:100%;max-width:600px}
h1{margin:0 0 6px;font-size:1.6rem}
.sub{margin:0 0 20px;color:var(--muted);font-size:.95rem}
.card{background:var(--surface);border:1px solid var(--border);border-radius:14px;padding:20px;margin-bottom:16px}
.drop{border:2px dashed var(--border);border-radius:12px;padding:34px 18px;text-align:center;cursor:pointer;transition:.15s border-color,.15s background}
.drop.over{border-color:var(--accent);background:rgba(180,125,239,.12)}
.drop strong{display:block;font-size:1.05rem;margin-bottom:6px}
.drop span{color:var(--muted);font-size:.88rem}
.row{display:flex;gap:10px;align-items:center;margin-top:14px;flex-wrap:wrap}
select,button{font:inherit;border-radius:9px;padding:9px 14px;border:1px solid var(--border);background:#292438;color:var(--text)}
button{background:var(--accent);color:#16141f;border:none;font-weight:600;cursor:pointer}
button:disabled{opacity:.5;cursor:not-allowed}
.list{list-style:none;padding:0;margin:0}
.item{padding:10px 0;border-bottom:1px solid rgba(76,62,99,.45);display:flex;flex-direction:column;gap:6px}
.item:last-child{border-bottom:none}
.top{display:flex;justify-content:space-between;gap:12px;font-size:.92rem}
.bar{height:6px;background:#2d273f;border-radius:4px;overflow:hidden}
.fill{height:100%;background:var(--accent);width:0;transition:width .1s}
.ok{color:var(--ok)}.err{color:var(--err)}
</style>
</head>
<body>
<div class="wrap">
<h1>NovelReader - Wi-Fi Book Uploader</h1>
<p class="sub">Drop <code>.epub</code> or <code>.txt</code> books here to send them directly to your PS Vita.</p>
<div class="card">
<div id="drop" class="drop">
<strong>Drag &amp; drop books here</strong>
<span>or click to choose .epub / .txt files (up to 32 MB each)</span>
<input id="picker" type="file" accept=".epub,.txt" multiple hidden>
</div>
<div class="row" id="shelfRow" style="display:none">
<label for="shelf" style="color:var(--muted);font-size:.9rem">Add to shelf:</label>
<select id="shelf"><option value="">None (Library only)</option></select>
</div>
</div>
<div class="card" id="queueCard" style="display:none">
<strong style="display:block;margin-bottom:8px">Transfers</strong>
<ul id="queue" class="list"></ul>
</div>
</div>
<script>
const drop=document.getElementById('drop'),picker=document.getElementById('picker'),queueCard=document.getElementById('queueCard'),queue=document.getElementById('queue'),shelfRow=document.getElementById('shelfRow'),shelfSel=document.getElementById('shelf');
fetch('/api/status').then(r=>r.json()).then(d=>{
  if(d.shelves&&d.shelves.length){
    shelfRow.style.display='flex';
    d.shelves.forEach(s=>{const o=document.createElement('option');o.value=s;o.textContent=s;shelfSel.appendChild(o);});
  }
}).catch(()=>{});
drop.onclick=()=>picker.click();
drop.ondragover=e=>{e.preventDefault();drop.classList.add('over');};
drop.ondragleave=()=>drop.classList.remove('over');
drop.ondrop=e=>{e.preventDefault();drop.classList.remove('over');enqueue(e.dataTransfer.files);};
picker.onchange=()=>{enqueue(picker.files);picker.value='';};
const pending=[];let busy=false;
function enqueue(files){
  for(const f of files) pending.push(f);
  if(!busy) next();
}
function next(){
  if(!pending.length){busy=false;return;}
  busy=true;queueCard.style.display='block';
  const file=pending.shift();
  const li=document.createElement('li');li.className='item';
  li.innerHTML='<div class="top"><span class="name"></span><span class="st">Uploading...</span></div><div class="bar"><div class="fill"></div></div>';
  li.querySelector('.name').textContent=file.name;
  const st=li.querySelector('.st'),fill=li.querySelector('.fill');
  queue.prepend(li);
  const fd=new FormData();
  if(shelfSel.value) fd.append('shelf',shelfSel.value);
  fd.append('file',file,file.name);
  const xhr=new XMLHttpRequest();
  xhr.open('POST','/upload');
  xhr.upload.onprogress=e=>{if(e.lengthComputable){const p=Math.round(e.loaded*100/e.total);fill.style.width=p+'%';st.textContent=p+'%';}};
  xhr.onload=()=>{
    try{
      const res=JSON.parse(xhr.responseText);
      if(xhr.status>=200&&xhr.status<300&&res.ok){fill.style.width='100%';st.textContent='Saved';st.className='st ok';}
      else{st.textContent=res.error||('Error '+xhr.status);st.className='st err';}
    }catch(_){st.textContent='Error '+xhr.status;st.className='st err';}
    next();
  };
  xhr.onerror=()=>{st.textContent='Connection lost';st.className='st err';next();};
  xhr.send(fd);
}
</script>
</body>
</html>)HTML";
            }
        } // namespace

        std::string sanitize_upload_filename(const std::string &raw)
        {
            if (raw.empty())
                return {};
            // Strip any directory prefix (/ or \).
            std::size_t slash = raw.find_last_of("/\\");
            std::string name = slash == std::string::npos ? raw : raw.substr(slash + 1);
            name = trim_ascii(name);
            if (name.empty() || name.size() > 180 || name.front() == '.')
                return {};
            if (!reader::valid_utf8(name))
                return {};
            for (unsigned char c : name)
                if (c < 0x20 || c == 0x7f || c == '/' || c == '\\' || c == ':' || c == '*' ||
                    c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
                    return {};
            if (!reader::is_epub_book(name) && !reader::is_text_book(name))
                return {};
            return name;
        }

        struct Server::Impl
        {
            std::mutex mutex;
            std::thread worker;
            std::atomic<bool> stop_flag{false};
            std::atomic<bool> is_running{false};
            std::atomic<std::uint16_t> bound_port{0};
            std::atomic<SocketHandle> listen_fd{invalid_socket};

            std::string books_dir;
            std::string ip;
            std::vector<std::string> shelves;
            Status status;
            std::vector<std::string> session_names;

            void set_active(bool uploading, const std::string &file = {}, std::size_t received = 0, std::size_t total = 0)
            {
                std::lock_guard<std::mutex> lock(mutex);
                status.uploading = uploading;
                status.active_file = file;
                status.active_received = received;
                status.active_total = total;
            }

            void record_upload(UploadedBook book)
            {
                std::lock_guard<std::mutex> lock(mutex);
                session_names.push_back(book.filename);
                status.newly_uploaded.push_back(std::move(book));
            }

            void handle_client(SocketHandle client)
            {
                set_timeouts(client, 10000, 10000);
                // Read HTTP request header
                std::string buf;
                buf.reserve(4096);
                std::size_t header_end = std::string::npos;
                char tmp[2048];
                while (header_end == std::string::npos && !stop_flag)
                {
                    if (buf.size() >= max_header_bytes)
                    {
                        send_response(client, 431, "Request Header Fields Too Large", "text/plain", "Headers too large");
                        return;
                    }
                    const int n = sock_recv(client, tmp, sizeof(tmp));
                    if (n <= 0)
                        return;
                    buf.append(tmp, static_cast<std::size_t>(n));
                    header_end = buf.find("\r\n\r\n");
                }
                if (header_end == std::string::npos)
                    return;

                const std::string header_block = buf.substr(0, header_end);
                std::string leftover = buf.substr(header_end + 4);

                // Parse request line
                const auto first_crlf = header_block.find("\r\n");
                const std::string req_line = first_crlf == std::string::npos ? header_block : header_block.substr(0, first_crlf);
                std::istringstream rl(req_line);
                std::string method, path, version;
                if (!(rl >> method >> path >> version))
                {
                    send_response(client, 400, "Bad Request", "text/plain", "Malformed request");
                    return;
                }
                const auto qmark = path.find('?');
                const std::string route = qmark == std::string::npos ? path : path.substr(0, qmark);

                // Parse headers
                std::size_t content_length = 0;
                bool has_content_length = false;
                std::string content_type;
                if (first_crlf != std::string::npos)
                {
                    std::size_t pos = first_crlf + 2;
                    while (pos < header_block.size())
                    {
                        const auto next = header_block.find("\r\n", pos);
                        const auto line = header_block.substr(pos, next == std::string::npos ? next : next - pos);
                        const auto colon = line.find(':');
                        if (colon != std::string::npos)
                        {
                            const auto k = to_lower_ascii(trim_ascii(line.substr(0, colon)));
                            const auto v = trim_ascii(line.substr(colon + 1));
                            if (k == "content-length")
                            {
                                try
                                {
                                    content_length = static_cast<std::size_t>(std::stoull(v));
                                    has_content_length = true;
                                }
                                catch (...)
                                {
                                    send_response(client, 400, "Bad Request", "application/json", "{\"ok\":false,\"error\":\"Invalid Content-Length\"}");
                                    return;
                                }
                            }
                            else if (k == "content-type")
                            {
                                content_type = v;
                            }
                        }
                        if (next == std::string::npos)
                            break;
                        pos = next + 2;
                    }
                }

                if (method == "GET" && route == "/")
                {
                    send_response(client, 200, "OK", "text/html; charset=utf-8", uploader_html());
                    return;
                }
                if (method == "GET" && route == "/favicon.ico")
                {
                    send_response(client, 204, "No Content", "text/plain", "");
                    return;
                }
                if (method == "GET" && route == "/api/status")
                {
                    std::ostringstream js;
                    {
                        std::lock_guard<std::mutex> lock(mutex);
                        js << "{\"version\":\"" << NOVELREADER_VERSION << "\",\"shelves\":[";
                        for (std::size_t i = 0; i < shelves.size(); ++i)
                        {
                            if (i)
                                js << ',';
                            js << '"' << json_escape(shelves[i]) << '"';
                        }
                        js << "],\"uploaded\":[";
                        for (std::size_t i = 0; i < session_names.size(); ++i)
                        {
                            if (i)
                                js << ',';
                            js << '"' << json_escape(session_names[i]) << '"';
                        }
                        js << "]}";
                    }
                    send_response(client, 200, "OK", "application/json; charset=utf-8", js.str());
                    return;
                }
                if (method == "POST" && route == "/upload")
                {
                    handle_upload(client, content_type, content_length, has_content_length, leftover);
                    return;
                }
                send_response(client, 404, "Not Found", "text/plain", "Not found");
            }

            void handle_upload(SocketHandle client, const std::string &content_type,
                               std::size_t content_length, bool has_content_length,
                               std::string &buffer)
            {
                if (!has_content_length || content_length == 0)
                {
                    send_response(client, 411, "Length Required", "application/json", "{\"ok\":false,\"error\":\"Content-Length required\"}");
                    return;
                }
                if (content_length > max_upload_bytes + 65536)
                {
                    send_response(client, 413, "Payload Too Large", "application/json", "{\"ok\":false,\"error\":\"File exceeds 32 MB limit\"}");
                    return;
                }
                const auto ct_lower = to_lower_ascii(content_type);
                if (ct_lower.find("multipart/form-data") == std::string::npos)
                {
                    send_response(client, 400, "Bad Request", "application/json", "{\"ok\":false,\"error\":\"Expected multipart/form-data\"}");
                    return;
                }
                const std::string boundary = extract_param(content_type, "boundary");
                if (boundary.empty() || boundary.size() > 128)
                {
                    send_response(client, 400, "Bad Request", "application/json", "{\"ok\":false,\"error\":\"Missing multipart boundary\"}");
                    return;
                }

                const std::string first_delim = "--" + boundary;
                const std::string next_delim = "\r\n--" + boundary;
                std::size_t body_read = buffer.size();
                if (body_read > content_length)
                {
                    buffer.resize(content_length);
                    body_read = content_length;
                }

                std::vector<char> chunk(io_chunk_bytes);
                auto fill_buffer = [&]() -> bool
                {
                    if (body_read >= content_length || stop_flag)
                        return false;
                    const std::size_t want = std::min(chunk.size(), content_length - body_read);
                    const int n = sock_recv(client, chunk.data(), want);
                    if (n <= 0)
                        return false;
                    buffer.append(chunk.data(), static_cast<std::size_t>(n));
                    body_read += static_cast<std::size_t>(n);
                    return true;
                };

                // Locate opening boundary
                while (buffer.find(first_delim) == std::string::npos)
                {
                    if (buffer.size() > max_part_header_bytes || !fill_buffer())
                    {
                        send_response(client, 400, "Bad Request", "application/json", "{\"ok\":false,\"error\":\"Malformed multipart body\"}");
                        return;
                    }
                }
                const auto start_pos = buffer.find(first_delim);
                buffer.erase(0, start_pos + first_delim.size());

                std::string target_shelf;
                std::vector<UploadedBook> saved_books;
                std::string last_error;

                for (;;)
                {
                    // Ensure at least 2 bytes for "--" (end) or "\r\n" (next part)
                    while (buffer.size() < 2 && fill_buffer())
                    {
                    }
                    if (buffer.size() < 2)
                        break;
                    if (buffer[0] == '-' && buffer[1] == '-')
                        break; // Closing boundary reached
                    if (buffer[0] == '\r' && buffer[1] == '\n')
                        buffer.erase(0, 2);
                    else
                        break;

                    // Read part headers
                    std::size_t part_hdr_end = buffer.find("\r\n\r\n");
                    while (part_hdr_end == std::string::npos)
                    {
                        if (buffer.size() >= max_part_header_bytes || !fill_buffer())
                            break;
                        part_hdr_end = buffer.find("\r\n\r\n");
                    }
                    if (part_hdr_end == std::string::npos)
                        break;

                    const std::string part_hdr = buffer.substr(0, part_hdr_end);
                    buffer.erase(0, part_hdr_end + 4);

                    std::string disp;
                    {
                        std::size_t p = 0;
                        while (p < part_hdr.size())
                        {
                            const auto nl = part_hdr.find("\r\n", p);
                            const auto line = part_hdr.substr(p, nl == std::string::npos ? nl : nl - p);
                            const auto col = line.find(':');
                            if (col != std::string::npos &&
                                to_lower_ascii(trim_ascii(line.substr(0, col))) == "content-disposition")
                            {
                                disp = trim_ascii(line.substr(col + 1));
                                break;
                            }
                            if (nl == std::string::npos)
                                break;
                            p = nl + 2;
                        }
                    }

                    const std::string field_name = extract_param(disp, "name");
                    const std::string raw_filename = extract_param(disp, "filename");

                    if (raw_filename.empty())
                    {
                        // Small form field (e.g., shelf)
                        std::string value;
                        bool found = false;
                        while (!found)
                        {
                            const auto dpos = buffer.find(next_delim);
                            if (dpos != std::string::npos)
                            {
                                if (value.size() < 128)
                                    value.append(buffer, 0, std::min<std::size_t>(dpos, 128 - value.size()));
                                buffer.erase(0, dpos + next_delim.size());
                                found = true;
                            }
                            else
                            {
                                const std::size_t keep = next_delim.size();
                                if (buffer.size() > keep)
                                {
                                    const std::size_t take = buffer.size() - keep;
                                    if (value.size() < 128)
                                        value.append(buffer, 0, std::min<std::size_t>(take, 128 - value.size()));
                                    buffer.erase(0, take);
                                }
                                if (!fill_buffer())
                                    break;
                            }
                        }
                        if (!found)
                            break;
                        if (field_name == "shelf")
                        {
                            const auto clean = reader::normalize_shelf_name(value);
                            if (reader::valid_shelf_name(clean))
                                target_shelf = clean;
                        }
                        continue;
                    }

                    // File part: sanitize and stream to temporary file
                    const std::string safe_name = sanitize_upload_filename(raw_filename);
                    std::string final_name;
                    std::string final_path;
                    std::string tmp_path;
                    std::ofstream out;
                    bool writing = false;
                    if (safe_name.empty())
                    {
                        last_error = "Invalid filename or unsupported format (only .epub and .txt).";
                    }
                    else
                    {
                        final_path = unique_destination(books_dir, safe_name, final_name);
                        if (final_path.empty())
                        {
                            last_error = "Could not allocate destination filename.";
                        }
                        else
                        {
                            // Stage inside a hidden .upload/ directory so scans ignore it while
                            // transferring, while keeping the basename non-dot-prefixed for open_publication().
                            const std::string stage_dir = books_dir + "/.upload";
                            mkdir(stage_dir.c_str(), 0777);
                            tmp_path = stage_dir + "/" + final_name;
                            out.open(tmp_path, std::ios::binary | std::ios::trunc);
                            if (out)
                            {
                                writing = true;
                                set_active(true, final_name, 0, content_length);
                            }
                            else
                            {
                                last_error = "Could not create file on storage.";
                            }
                        }
                    }

                    std::size_t file_bytes = 0;
                    bool write_failed = false;
                    bool oversized = false;
                    bool found_end = false;

                    while (!found_end)
                    {
                        const auto dpos = buffer.find(next_delim);
                        const std::size_t emit = dpos != std::string::npos
                                                     ? dpos
                                                     : (buffer.size() > next_delim.size() ? buffer.size() - next_delim.size() : 0);
                        if (emit > 0)
                        {
                            if (writing && !write_failed && !oversized)
                            {
                                if (file_bytes + emit > max_upload_bytes)
                                {
                                    oversized = true;
                                }
                                else
                                {
                                    out.write(buffer.data(), static_cast<std::streamsize>(emit));
                                    if (!out)
                                        write_failed = true;
                                    else
                                    {
                                        file_bytes += emit;
                                        set_active(true, final_name, file_bytes, content_length);
                                    }
                                }
                            }
                            buffer.erase(0, emit);
                        }
                        if (dpos != std::string::npos)
                        {
                            buffer.erase(0, next_delim.size());
                            found_end = true;
                        }
                        else if (!fill_buffer())
                        {
                            break;
                        }
                    }

                    if (writing)
                    {
                        out.close();
                        set_active(false);
                        if (!found_end || stop_flag)
                        {
                            std::remove(tmp_path.c_str());
                            last_error = "Upload interrupted.";
                            break;
                        }
                        if (oversized)
                        {
                            std::remove(tmp_path.c_str());
                            last_error = "File exceeds 32 MB limit.";
                            continue;
                        }
                        if (write_failed || file_bytes == 0)
                        {
                            std::remove(tmp_path.c_str());
                            last_error = file_bytes == 0 ? "Uploaded file is empty." : "Write failed. Check free space.";
                            continue;
                        }
                        std::string val_error;
                        if (!validate_uploaded_book(tmp_path, final_name, val_error))
                        {
                            std::remove(tmp_path.c_str());
                            last_error = val_error.empty() ? "Uploaded file is not a valid book." : val_error;
                            continue;
                        }
                        if (std::rename(tmp_path.c_str(), final_path.c_str()) != 0)
                        {
                            std::remove(tmp_path.c_str());
                            last_error = "Could not save uploaded file.";
                            continue;
                        }
                        UploadedBook saved{final_path, final_name, target_shelf, file_bytes};
                        saved_books.push_back(saved);
                        record_upload(std::move(saved));
                    }
                    else if (!found_end)
                    {
                        break;
                    }
                }

                set_active(false);
                if (!saved_books.empty())
                {
                    std::ostringstream js;
                    js << "{\"ok\":true,\"count\":" << saved_books.size() << ",\"files\":[";
                    for (std::size_t i = 0; i < saved_books.size(); ++i)
                    {
                        if (i)
                            js << ',';
                        js << '"' << json_escape(saved_books[i].filename) << '"';
                    }
                    js << "]}";
                    send_response(client, 200, "OK", "application/json; charset=utf-8", js.str());
                }
                else
                {
                    const std::string err = last_error.empty() ? "No valid book uploaded." : last_error;
                    send_response(client, 400, "Bad Request", "application/json; charset=utf-8",
                                  "{\"ok\":false,\"error\":\"" + json_escape(err) + "\"}");
                }
            }

            void serve_loop()
            {
                while (!stop_flag)
                {
                    const SocketHandle lfd = listen_fd.load();
                    if (lfd < 0)
                        break;
#ifdef __vita__
                    SceNetSockaddrIn client_addr{};
                    unsigned int addrlen = sizeof(client_addr);
                    const SocketHandle client = sceNetAccept(lfd, reinterpret_cast<SceNetSockaddr *>(&client_addr), &addrlen);
#else
                    struct sockaddr_in client_addr{};
                    socklen_t addrlen = sizeof(client_addr);
                    const SocketHandle client = ::accept(lfd, reinterpret_cast<struct sockaddr *>(&client_addr), &addrlen);
#endif
                    if (client < 0)
                        continue; // Timeout or aborted on stop
                    if (!stop_flag)
                        handle_client(client);
                    close_socket(client);
                }
                is_running.store(false);
            }
        };

        Server::Server() : impl_(new Impl()) {}
        Server::~Server() { stop(); }

        bool Server::start(const std::string &books_dir, const std::string &ip,
                           std::vector<std::string> shelves, std::uint16_t port)
        {
            stop();
            impl_->stop_flag.store(false);
            impl_->books_dir = books_dir;
            impl_->ip = ip;
            impl_->shelves = std::move(shelves);
            impl_->session_names.clear();
            {
                std::lock_guard<std::mutex> lock(impl_->mutex);
                impl_->status = {};
                impl_->status.ip = ip;
            }

            const std::uint16_t max_try = port == default_port ? static_cast<std::uint16_t>(default_port + 5) : port;
            SocketHandle fd = invalid_socket;
            std::uint16_t chosen_port = 0;

            for (std::uint16_t try_port = port; try_port <= max_try; ++try_port)
            {
#ifdef __vita__
                fd = sceNetSocket("NovelReaderHTTP", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
#else
                fd = ::socket(AF_INET, SOCK_STREAM, 0);
#endif
                if (fd < 0)
                {
                    std::lock_guard<std::mutex> lock(impl_->mutex);
                    impl_->status.error = "Could not create network socket.";
                    return false;
                }
                const int reuse = 1;
#ifdef __vita__
                sceNetSetsockopt(fd, SCE_NET_SOL_SOCKET, SCE_NET_SO_REUSEADDR, &reuse, sizeof(reuse));
                set_timeouts(fd, 500, 5000);
                SceNetSockaddrIn addr{};
                addr.sin_len = sizeof(addr);
                addr.sin_family = SCE_NET_AF_INET;
                addr.sin_port = sceNetHtons(try_port);
                addr.sin_addr.s_addr = SCE_NET_INADDR_ANY;
                if (sceNetBind(fd, reinterpret_cast<const SceNetSockaddr *>(&addr), sizeof(addr)) >= 0 &&
                    sceNetListen(fd, 4) >= 0)
                {
                    chosen_port = try_port;
                    break;
                }
#else
                ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
                set_timeouts(fd, 250, 5000);
                struct sockaddr_in addr{};
                addr.sin_family = AF_INET;
                addr.sin_port = htons(try_port);
                addr.sin_addr.s_addr = htonl(INADDR_ANY);
                if (::bind(fd, reinterpret_cast<const struct sockaddr *>(&addr), sizeof(addr)) == 0 &&
                    ::listen(fd, 4) == 0)
                {
                    struct sockaddr_in bound{};
                    socklen_t len = sizeof(bound);
                    if (::getsockname(fd, reinterpret_cast<struct sockaddr *>(&bound), &len) == 0)
                        chosen_port = ntohs(bound.sin_port);
                    else
                        chosen_port = try_port;
                    break;
                }
#endif
                close_socket(fd);
                fd = invalid_socket;
                if (try_port == max_try)
                    break;
            }

            if (fd < 0)
            {
                std::lock_guard<std::mutex> lock(impl_->mutex);
                impl_->status.error = "Could not bind HTTP port. Try again later.";
                return false;
            }

            impl_->listen_fd.store(fd);
            impl_->bound_port.store(chosen_port);
            impl_->is_running.store(true);
            {
                std::lock_guard<std::mutex> lock(impl_->mutex);
                impl_->status.running = true;
                impl_->status.port = chosen_port;
                impl_->status.url = "http://" + ip + ":" + std::to_string(chosen_port);
                impl_->status.error.clear();
            }
            try
            {
                impl_->worker = std::thread([this]
                                            { impl_->serve_loop(); });
            }
            catch (const std::exception &e)
            {
                impl_->is_running.store(false);
                close_socket(fd);
                impl_->listen_fd.store(invalid_socket);
                std::lock_guard<std::mutex> lock(impl_->mutex);
                impl_->status.running = false;
                impl_->status.error = std::string("Could not start Wi-Fi server: ") + e.what();
                return false;
            }
            return true;
        }

        void Server::stop()
        {
            impl_->stop_flag.store(true);
            const SocketHandle fd = impl_->listen_fd.exchange(invalid_socket);
            if (fd >= 0)
            {
                abort_socket(fd);
                close_socket(fd);
            }
            if (impl_->worker.joinable())
                impl_->worker.join();
            impl_->is_running.store(false);
            impl_->bound_port.store(0);
            std::lock_guard<std::mutex> lock(impl_->mutex);
            impl_->status.running = false;
            impl_->status.uploading = false;
        }

        bool Server::running() const { return impl_->is_running.load(); }
        std::uint16_t Server::port() const { return impl_->bound_port.load(); }

        Status Server::poll()
        {
            std::lock_guard<std::mutex> lock(impl_->mutex);
            Status out = impl_->status;
            out.running = impl_->is_running.load();
            impl_->status.newly_uploaded.clear();
            return out;
        }
    } // namespace wifi
} // namespace reader
