#include "reader.hpp"
#include "file_io.hpp"
#include <algorithm>
#include <cctype>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <fstream>
#include <set>

namespace reader
{
    bool allowed_storage_root(const std::string &path)
    {
        for (const char *prefix : {"ux0:/", "uma0:/", "imc0:/", "grw0:/"})
        {
            const std::size_t len = std::char_traits<char>::length(prefix);
            if (path.size() >= len && path.compare(0, len, prefix) == 0)
                return true;
        }
        return false;
    }
    bool is_storage_root_path(const std::string &path)
    {
        return path == "ux0:/" || path == "uma0:/" || path == "imc0:/" || path == "grw0:/";
    }
    bool valid_device_path(const std::string &path)
    {
        const auto colon = path.find(':');
        if (colon == std::string::npos || colon < 2 || colon > 8 || path.size() > 768 ||
            path.size() <= colon + 2 || path[colon + 1] != '/')
            return false;
        for (std::size_t i = 0; i < colon; ++i)
            if (!std::isalnum(static_cast<unsigned char>(path[i])))
                return false;
        std::size_t at = colon + 2;
        while (at < path.size())
        {
            const auto end = path.find('/', at);
            if (!valid_library_component(path.substr(at, end == std::string::npos ? end : end - at)))
                return false;
            if (end == std::string::npos)
                return true;
            at = end + 1;
        }
        return false;
    }
    std::string library_identity(const std::string &path, const std::string &directory)
    {
        const auto prefix = directory + '/';
        if (path.compare(0, prefix.size(), prefix) == 0)
            return path.substr(prefix.size());
        // Vita accepts both ux0:data and ux0:/data. Keep pre-existing save IDs.
        auto absolute = prefix;
        const auto colon = absolute.find(':');
        if (colon != std::string::npos && absolute[colon + 1] != '/')
            absolute.insert(colon + 1, "/");
        return path.compare(0, absolute.size(), absolute) == 0 ? path.substr(absolute.size()) : path;
    }
    std::string library_book_path(const std::string &identity, const std::string &directory)
    {
        return valid_device_path(identity) ? identity : directory + '/' + identity;
    }
    bool valid_library_component(const std::string &name)
    {
        if (name.empty() || name.front() == '.' || name.find_first_of("/\\:") != std::string::npos || !valid_utf8(name))
            return false;
        for (unsigned char ch : name)
            if (ch < 0x20 || ch == 0x7f)
                return false;
        return true;
    }
    namespace
    {
        void validate_folder(const std::string &folder)
        {
            if (folder.size() > 768)
                throw std::invalid_argument("Folder path is too long.");
            if (folder.empty())
                return;
            std::size_t at = 0;
            while (at < folder.size())
            {
                const auto end = folder.find('/', at);
                if (!valid_library_component(folder.substr(at, end == std::string::npos ? end : end - at)))
                    throw std::invalid_argument("Invalid library folder path.");
                if (end == std::string::npos)
                    return;
                at = end + 1;
                if (at == folder.size())
                    throw std::invalid_argument("Invalid library folder path.");
            }
        }
    }
    std::string child_library_folder(const std::string &folder, const std::string &name)
    {
        validate_folder(folder);
        if (!valid_library_component(name))
            throw std::invalid_argument("Invalid library folder name.");
        auto result = folder.empty() ? name : folder + '/' + name;
        validate_folder(result);
        return result;
    }
    std::string parent_library_folder(const std::string &folder)
    {
        validate_folder(folder);
        const auto slash = folder.find_last_of('/');
        return slash == std::string::npos ? "" : folder.substr(0, slash);
    }

    namespace
    {
        bool valid_book_identity(const std::string &name)
        {
            if (valid_device_path(name))
                return is_supported_book(name);
            try
            {
                validate_folder(name);
            }
            catch (const std::invalid_argument &)
            {
                return false;
            }
            return !name.empty() && is_supported_book(name);
        }
    }
    bool load_library(const std::string &path, std::vector<std::string> &books)
    {
        std::ifstream in(path, std::ios::binary);
        if (!in)
            return false;
        std::string line;
        if (!std::getline(in, line) || line != "NRLIBRARY1")
            return false;
        std::vector<std::string> result;
        std::set<std::string> seen;
        while (std::getline(in, line))
        {
            if (result.size() >= 20000 || !valid_book_identity(line))
                return false;
            if (seen.insert(line).second)
                result.push_back(line);
        }
        if (!in.eof())
            return false;
        books = std::move(result);
        return true;
    }
    bool save_library(const std::string &path, const std::vector<std::string> &books)
    {
        if (books.size() > 20000)
            return false;
        for (const auto &book : books)
            if (!valid_book_identity(book))
                return false;
        return detail::atomic_write_stream(path, [&](std::ostream &output)
                                           {
            output << "NRLIBRARY1\n";
            std::set<std::string> seen;
            for (const auto &book : books)
                if (seen.insert(book).second)
                    output << book << '\n'; });
    }
    bool load_ignored_books(const std::string &path, std::vector<std::string> &books)
    {
        std::ifstream in(path, std::ios::binary);
        if (!in)
            return false;
        std::string line;
        if (!std::getline(in, line) || line != "NRIGNORE1")
            return false;
        std::vector<std::string> result;
        std::set<std::string> seen;
        while (std::getline(in, line))
        {
            if (result.size() >= 20000 || !valid_book_identity(line))
                return false;
            if (seen.insert(line).second)
                result.push_back(line);
        }
        if (!in.eof())
            return false;
        books = std::move(result);
        return true;
    }
    bool save_ignored_books(const std::string &path, const std::vector<std::string> &books)
    {
        if (books.size() > 20000)
            return false;
        for (const auto &book : books)
            if (!valid_book_identity(book))
                return false;
        return detail::atomic_write_stream(path, [&](std::ostream &output)
                                           {
            output << "NRIGNORE1\n";
            std::set<std::string> seen;
            for (const auto &book : books)
                if (seen.insert(book).second)
                    output << book << '\n'; });
    }
    namespace
    {
        std::string fold_ascii_lower(std::string value)
        {
            for (auto &ch : value)
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            return value;
        }
        std::vector<std::string>::iterator find_shelf_ci(std::vector<std::string> &shelves, const std::string &name)
        {
            const auto needle = fold_ascii_lower(name);
            return std::find_if(shelves.begin(), shelves.end(), [&](const std::string &existing)
                                { return fold_ascii_lower(existing) == needle; });
        }
        std::vector<std::string>::const_iterator find_shelf_ci(const std::vector<std::string> &shelves, const std::string &name)
        {
            const auto needle = fold_ascii_lower(name);
            return std::find_if(shelves.begin(), shelves.end(), [&](const std::string &existing)
                                { return fold_ascii_lower(existing) == needle; });
        }
    }
    std::string normalize_shelf_name(const std::string &name)
    {
        std::size_t begin = 0, end = name.size();
        while (begin < end && (name[begin] == ' ' || name[begin] == '\t' || name[begin] == '\r' || name[begin] == '\n'))
            ++begin;
        while (end > begin && (name[end - 1] == ' ' || name[end - 1] == '\t' || name[end - 1] == '\r' || name[end - 1] == '\n'))
            --end;
        return name.substr(begin, end - begin);
    }
    bool valid_shelf_name(const std::string &name)
    {
        if (name.empty() || name.size() > max_shelf_name_bytes || !valid_utf8(name))
            return false;
        if (name.front() == ' ' || name.back() == ' ')
            return false;
        for (unsigned char ch : name)
            if (ch < 0x20 || ch == 0x7f)
                return false;
        return true;
    }
    bool load_shelves(const std::string &path, ShelfStore &store)
    {
        std::ifstream in(path, std::ios::binary);
        if (!in)
            return false;
        std::string line;
        if (!std::getline(in, line) || line != "NRSHELVES1")
            return false;
        ShelfStore result;
        std::size_t assign_count = 0;
        while (std::getline(in, line))
        {
            if (line.empty())
                continue;
            std::istringstream row(line);
            std::string tag;
            if (!(row >> tag))
                return false;
            if (tag == "SHELF")
            {
                std::string name;
                if (!(row >> std::quoted(name)) || !valid_shelf_name(name) || result.shelves.size() >= max_shelves)
                    return false;
                if (find_shelf_ci(result.shelves, name) == result.shelves.end())
                    result.shelves.push_back(std::move(name));
            }
            else if (tag == "ASSIGN")
            {
                std::string book_id, shelf_name;
                if (!(row >> std::quoted(book_id) >> std::quoted(shelf_name)) || !valid_book_identity(book_id) || !valid_shelf_name(shelf_name))
                    return false;
                const auto found = find_shelf_ci(result.shelves, shelf_name);
                if (found == result.shelves.end() || assign_count >= 200000)
                    return false;
                auto &list = result.assignments[book_id];
                if (std::find(list.begin(), list.end(), *found) == list.end())
                {
                    list.push_back(*found);
                    ++assign_count;
                }
            }
            else
                return false;
        }
        if (!in.eof())
            return false;
        store = std::move(result);
        return true;
    }
    bool save_shelves(const std::string &path, const ShelfStore &store)
    {
        if (store.shelves.size() > max_shelves)
            return false;
        for (const auto &shelf : store.shelves)
            if (!valid_shelf_name(shelf))
                return false;
        for (const auto &entry : store.assignments)
        {
            if (!valid_book_identity(entry.first))
                return false;
            for (const auto &shelf : entry.second)
                if (!valid_shelf_name(shelf))
                    return false;
        }
        return detail::atomic_write_stream(path, [&](std::ostream &output)
                                           {
            output << "NRSHELVES1\n";
            for (const auto &shelf : store.shelves)
                output << "SHELF " << std::quoted(shelf) << '\n';
            for (const auto &entry : store.assignments)
            {
                for (const auto &shelf : entry.second)
                {
                    if (find_shelf_ci(store.shelves, shelf) != store.shelves.end())
                        output << "ASSIGN " << std::quoted(entry.first) << ' ' << std::quoted(shelf) << '\n';
                }
            } });
    }
    bool add_shelf(ShelfStore &store, const std::string &name)
    {
        const auto clean = normalize_shelf_name(name);
        if (!valid_shelf_name(clean) || store.shelves.size() >= max_shelves)
            return false;
        if (find_shelf_ci(store.shelves, clean) != store.shelves.end())
            return false;
        store.shelves.push_back(clean);
        return true;
    }
    bool rename_shelf(ShelfStore &store, const std::string &old_name, const std::string &new_name)
    {
        const auto clean = normalize_shelf_name(new_name);
        if (!valid_shelf_name(clean))
            return false;
        const auto existing = find_shelf_ci(store.shelves, old_name);
        if (existing == store.shelves.end())
            return false;
        const auto conflict = find_shelf_ci(store.shelves, clean);
        if (conflict != store.shelves.end() && conflict != existing)
            return false;
        const std::string prev = *existing;
        *existing = clean;
        for (auto &entry : store.assignments)
            for (auto &assigned : entry.second)
                if (assigned == prev)
                    assigned = clean;
        return true;
    }
    bool delete_shelf(ShelfStore &store, const std::string &name)
    {
        const auto existing = find_shelf_ci(store.shelves, name);
        if (existing == store.shelves.end())
            return false;
        const std::string target = *existing;
        store.shelves.erase(existing);
        for (auto it = store.assignments.begin(); it != store.assignments.end();)
        {
            auto &list = it->second;
            list.erase(std::remove(list.begin(), list.end(), target), list.end());
            if (list.empty())
                it = store.assignments.erase(it);
            else
                ++it;
        }
        return true;
    }
    bool toggle_book_shelf(ShelfStore &store, const std::string &book_id, const std::string &shelf)
    {
        if (!valid_book_identity(book_id))
            return false;
        const auto found_shelf = find_shelf_ci(store.shelves, shelf);
        if (found_shelf == store.shelves.end())
            return false;
        auto &list = store.assignments[book_id];
        const auto it = std::find(list.begin(), list.end(), *found_shelf);
        if (it != list.end())
        {
            list.erase(it);
            if (list.empty())
                store.assignments.erase(book_id);
            return false; // Removed
        }
        list.push_back(*found_shelf);
        return true; // Added
    }
    bool book_in_shelf(const ShelfStore &store, const std::string &book_id, const std::string &shelf)
    {
        const auto it = store.assignments.find(book_id);
        if (it == store.assignments.end())
            return false;
        return find_shelf_ci(it->second, shelf) != it->second.end();
    }
    std::vector<std::string> book_shelves(const ShelfStore &store, const std::string &book_id)
    {
        const auto it = store.assignments.find(book_id);
        return it == store.assignments.end() ? std::vector<std::string>{} : it->second;
    }
    void remove_book_shelves(ShelfStore &store, const std::string &book_id)
    {
        store.assignments.erase(book_id);
    }
    void rename_book_shelves(ShelfStore &store, const std::string &old_id, const std::string &new_id)
    {
        const auto it = store.assignments.find(old_id);
        if (it == store.assignments.end() || old_id == new_id)
            return;
        auto list = std::move(it->second);
        store.assignments.erase(it);
        store.assignments[new_id] = std::move(list);
    }

    bool reading_started(const Progress &progress)
    {
        return progress.last_read > 0 || progress.percent >= 0 || progress.offset > 0 || progress.chapter > 0;
    }

    int reading_percent(std::size_t chapter, std::size_t chapters, std::size_t offset,
                        std::size_t text_size, bool final_page)
    {
        if (!chapters)
            return 0;
        chapter = std::min(chapter, chapters - 1);
        if (final_page && chapter + 1 == chapters)
            return 100;
        const auto fraction = final_page ? 1.0 : text_size ? static_cast<double>(std::min(offset, text_size)) / text_size
                                                           : 0.0;
        return std::min(99, static_cast<int>(100.0 * (chapter + fraction) / chapters));
    }

    std::vector<std::size_t> library_order(const std::vector<LibraryItem> &items, LibrarySort sort, LibraryFilter filter,
                                           const ShelfStore *shelves, const std::string &active_shelf)
    {
        const bool filter_shelf = shelves != nullptr && !active_shelf.empty();
        std::vector<std::size_t> order;
        for (std::size_t i = 0; i < items.size(); ++i)
        {
            if (items[i].directory)
            {
                order.push_back(i);
                continue;
            }
            if (filter_shelf && (items[i].guide || !book_in_shelf(*shelves, items[i].filename, active_shelf)))
                continue;
            if (filter == LibraryFilter::Reading && (items[i].guide || !reading_started(items[i].progress) || items[i].progress.percent == 100))
                continue;
            if (filter == LibraryFilter::Finished && (items[i].guide || items[i].progress.percent != 100))
                continue;
            order.push_back(i);
        }
        const auto folded = [](std::string value)
        {
            for (auto &ch : value)
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            return value;
        };
        // A comparator runs O(n log n) times; normalize each title only once.
        std::vector<std::string> titles(items.size());
        for (const auto i : order)
            titles[i] = folded(items[i].title);
        std::sort(order.begin(), order.end(), [&](std::size_t left, std::size_t right)
                  {
                      const auto &a = items[left];
                      const auto &b = items[right];
                      if (a.directory != b.directory)
                          return a.directory;
                      if (a.guide != b.guide)
                          return !a.guide;
                      if (!a.directory && sort == LibrarySort::Recent && a.progress.last_read != b.progress.last_read)
                          return a.progress.last_read > b.progress.last_read;
                      if (!a.directory && sort == LibrarySort::Progress && a.progress.percent != b.progress.percent)
                          return a.progress.percent > b.progress.percent;
                      const auto &title_a = titles[left];
                      const auto &title_b = titles[right];
                      return title_a == title_b ? a.filename < b.filename : title_a < title_b; });
        return order;
    }
} // namespace reader