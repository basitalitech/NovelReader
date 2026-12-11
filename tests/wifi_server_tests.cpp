#include "wifi_server.hpp"
#include "reader.hpp"
#include <arpa/inet.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <netinet/in.h>
#include <sstream>
#include <stdexcept>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

namespace
{
    void check(bool ok, const char *msg)
    {
        if (!ok)
            throw std::runtime_error(msg);
    }

    std::string http_exchange(std::uint16_t port, const std::string &request, std::size_t split_chunk = 0)
    {
        int fd = ::socket(AF_INET, SOCK_STREAM, 0);
        check(fd >= 0, "Could not create test socket");
        struct sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        check(::connect(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) == 0, "Could not connect to WifiServer");

        if (split_chunk == 0)
        {
            std::size_t sent = 0;
            while (sent < request.size())
            {
                ssize_t n = ::send(fd, request.data() + sent, request.size() - sent, 0);
                check(n > 0, "Send failed");
                sent += static_cast<std::size_t>(n);
            }
        }
        else
        {
            for (std::size_t off = 0; off < request.size(); off += split_chunk)
            {
                const std::size_t n = std::min(split_chunk, request.size() - off);
                check(::send(fd, request.data() + off, n, 0) == static_cast<ssize_t>(n), "Chunked send failed");
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }

        std::string response;
        char buf[2048];
        for (;;)
        {
            ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
            if (n <= 0)
                break;
            response.append(buf, static_cast<std::size_t>(n));
        }
        ::close(fd);
        return response;
    }

    std::string multipart_upload(const std::string &boundary, const std::string &filename,
                                 const std::string &content, const std::string &shelf = {})
    {
        std::ostringstream body;
        if (!shelf.empty())
        {
            body << "--" << boundary << "\r\n"
                 << "Content-Disposition: form-data; name=\"shelf\"\r\n\r\n"
                 << shelf << "\r\n";
        }
        body << "--" << boundary << "\r\n"
             << "Content-Disposition: form-data; name=\"file\"; filename=\"" << filename << "\"\r\n"
             << "Content-Type: application/octet-stream\r\n\r\n"
             << content << "\r\n"
             << "--" << boundary << "--\r\n";
        const std::string b = body.str();
        std::ostringstream req;
        req << "POST /upload HTTP/1.1\r\n"
            << "Host: 127.0.0.1\r\n"
            << "Content-Type: multipart/form-data; boundary=" << boundary << "\r\n"
            << "Content-Length: " << b.size() << "\r\n\r\n"
            << b;
        return req.str();
    }
} // namespace

int main()
{
    char pattern[] = "./wifi-tests-XXXXXX";
    const char *created = mkdtemp(pattern);
    if (!created)
        return 1;
    const std::string dir(created);
    int status = 0;
    try
    {
        // Filename sanitization unit checks
        check(reader::wifi::sanitize_upload_filename("Novel.epub") == "Novel.epub", "Valid epub rejected");
        check(reader::wifi::sanitize_upload_filename("C:\\Users\\test\\Story.TXT") == "Story.TXT", "Windows path strip failed");
        check(reader::wifi::sanitize_upload_filename("../../etc/Story.txt") == "Story.txt", "POSIX path strip failed");
        check(reader::wifi::sanitize_upload_filename(".hidden.txt").empty(), "Hidden file accepted");
        check(reader::wifi::sanitize_upload_filename("malware.exe").empty(), "Unsupported extension accepted");
        check(reader::wifi::sanitize_upload_filename("bad:name.txt").empty(), "Colon in filename accepted");

        reader::wifi::Server server;
        check(server.start(dir, "127.0.0.1", {"Favorites", "Sci-Fi"}, 0), "Server failed to start on ephemeral port");
        const auto port = server.port();
        check(port != 0 && server.running(), "Server did not report bound port");

        // 1. GET / serves embedded HTML drag-and-drop UI
        const auto index_res = http_exchange(port, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
        check(index_res.find("200 OK") != std::string::npos &&
                  index_res.find("NovelReader Wi-Fi Upload") != std::string::npos,
              "GET / did not return uploader HTML");

        // 2. GET /api/status lists configured shelves
        const auto status_res = http_exchange(port, "GET /api/status HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
        check(status_res.find("200 OK") != std::string::npos &&
                  status_res.find("\"Favorites\"") != std::string::npos &&
                  status_res.find("\"Sci-Fi\"") != std::string::npos,
              "GET /api/status missing shelves");

        // 3. POST /upload valid TXT with shelf + chunked TCP writes splitting boundary
        const std::string story = "Chapter 1\n\nOnce upon a time on PS Vita.\n";
        const auto up1 = http_exchange(port, multipart_upload("----NRTestBoundary123", "MyBook.txt", story, "Favorites"), 17);
        check(up1.find("200 OK") != std::string::npos && up1.find("\"ok\":true") != std::string::npos,
              "Chunked TXT upload failed");
        auto st = server.poll();
        check(st.newly_uploaded.size() == 1 &&
                  st.newly_uploaded[0].filename == "MyBook.txt" &&
                  st.newly_uploaded[0].shelf == "Favorites" &&
                  st.newly_uploaded[0].bytes == story.size(),
              "Server poll did not report uploaded book with shelf");
        check(server.poll().newly_uploaded.empty(), "Server poll did not drain newly_uploaded");

        // 4. Duplicate filename auto-suffixes non-destructively
        const std::string story2 = "Second copy content.\n";
        const auto up2 = http_exchange(port, multipart_upload("----NRTestBoundary456", "MyBook.txt", story2));
        check(up2.find("200 OK") != std::string::npos && up2.find("MyBook (2).txt") != std::string::npos,
              "Duplicate filename did not auto-suffix");
        st = server.poll();
        check(st.newly_uploaded.size() == 1 && st.newly_uploaded[0].filename == "MyBook (2).txt",
              "Poll did not report auto-suffixed book");
        {
            std::ifstream f1(dir + "/MyBook.txt");
            std::string line;
            std::getline(f1, line);
            check(line == "Chapter 1", "Original file was overwritten by duplicate upload");
        }

        // 5. Reject unsupported extension, hidden file, corrupt EPUB, and oversized Content-Length
        const auto bad_ext = http_exchange(port, multipart_upload("----NRBad1", "script.sh", "echo hi"));
        check(bad_ext.find("400 Bad Request") != std::string::npos, "Unsupported extension was accepted");

        const auto bad_epub = http_exchange(port, multipart_upload("----NRBad2", "broken.epub", "not a zip archive"));
        check(bad_epub.find("400 Bad Request") != std::string::npos, "Corrupt EPUB was accepted");
        check(access((dir + "/broken.epub").c_str(), F_OK) != 0 &&
                  access((dir + "/.upload/broken.epub").c_str(), F_OK) != 0,
              "Rejected upload left file or .tmp behind");

        const auto too_big = http_exchange(port,
                                           "POST /upload HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                           "Content-Type: multipart/form-data; boundary=x\r\n"
                                           "Content-Length: 99999999\r\n\r\n");
        check(too_big.find("413 Payload Too Large") != std::string::npos, "Oversized Content-Length was not rejected");

        server.stop();
        check(!server.running(), "Server did not stop cleanly");
        std::cout << "Wi-Fi book uploader tests passed\n";
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        status = 1;
    }
    std::remove((dir + "/MyBook.txt").c_str());
    std::remove((dir + "/MyBook (2).txt").c_str());
    rmdir((dir + "/.upload").c_str());
    rmdir(dir.c_str());
    return status;
}
