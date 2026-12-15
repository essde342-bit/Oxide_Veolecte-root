#pragma once

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <string>
#include <sys/types.h>
#include <unistd.h>
#include <utility>
#include <vector>

struct MemoryRegion {
    uintptr_t start{};
    uintptr_t end{};
    char perms[5]{};
    uintptr_t offset{};
    std::string path;
};

class MemoryScanner {
public:
    MemoryScanner() = default;
    ~MemoryScanner() { detach(); }

    MemoryScanner(const MemoryScanner&) = delete;
    MemoryScanner& operator=(const MemoryScanner&) = delete;

    bool attach(const std::string& process_name) {
        detach();

        target_pid_ = find_pid(process_name);
        if (target_pid_ <= 0) {
            std::cerr << "Process not found: " << process_name << '\n';
            return false;
        }

        const std::string mem_path =
            "/proc/" + std::to_string(target_pid_) + "/mem";

        mem_fd_ = open(mem_path.c_str(), O_RDONLY | O_CLOEXEC);
        if (mem_fd_ == -1) {
            std::cerr << "Cannot open process memory (errno "
                      << errno << "): " << std::strerror(errno) << '\n';
            target_pid_ = -1;
            return false;
        }

        parse_maps();
        if (regions_.empty()) {
            std::cerr << "No memory mappings could be read.\n";
            detach();
            return false;
        }
        return true;
    }

    void detach() {
        if (mem_fd_ != -1) {
            close(mem_fd_);
            mem_fd_ = -1;
        }
        target_pid_ = -1;
        regions_.clear();
    }

    bool read_memory(uintptr_t address, void* buffer, size_t size) const {
        if (mem_fd_ == -1 || buffer == nullptr || size == 0) {
            return false;
        }

        const ssize_t result =
            pread(mem_fd_, buffer, size, static_cast<off_t>(address));
        return result >= 0 && static_cast<size_t>(result) == size;
    }

    template <typename T>
    bool read(uintptr_t address, T& out) const {
        return read_memory(address, &out, sizeof(T));
    }

    std::vector<MemoryRegion> get_readable_regions() const {
        std::vector<MemoryRegion> readable;
        for (const auto& region : regions_) {
            if (region.perms[0] == 'r') {
                readable.push_back(region);
            }
        }
        return readable;
    }

    void scan_for_float_arrays(float min_val,
                               float max_val,
                               size_t min_count = 3) const {
        if (min_val > max_val || min_count == 0 || min_count > 16) {
            std::cerr << "Invalid scan range or float count.\n";
            return;
        }

        std::cout << "Scanning readable mappings for " << min_count
                  << " consecutive floats in [" << min_val << ", "
                  << max_val << "]\n";

        size_t found = 0;
        for (const auto& region : get_readable_regions()) {
            if (region.end <= region.start) {
                continue;
            }

            const size_t region_size =
                static_cast<size_t>(region.end - region.start);

            // Avoid large allocations and keep the scan bounded.
            if (region_size > 100U * 1024U * 1024U) {
                continue;
            }

            std::vector<uint8_t> buffer(region_size);
            if (!read_memory(region.start, buffer.data(), region_size)) {
                continue;
            }

            const size_t required = sizeof(float) * min_count;
            for (size_t i = 0; i <= region_size - std::min(region_size, required);
                 i += sizeof(float)) {
                if (i + required > region_size) {
                    break;
                }

                bool valid = true;
                std::vector<float> values;
                values.reserve(min_count);

                for (size_t j = 0; j < min_count; ++j) {
                    float value = 0.0F;
                    std::memcpy(&value,
                                buffer.data() + i + j * sizeof(float),
                                sizeof(float));

                    if (!std::isfinite(value) ||
                        value < min_val || value > max_val) {
                        valid = false;
                        break;
                    }
                    values.push_back(value);
                }

                if (!valid) {
                    continue;
                }

                std::cout << "Candidate at 0x" << std::hex
                          << (region.start + i) << std::dec << ": ";
                for (float value : values) {
                    std::cout << value << ' ';
                }
                std::cout << '[' << region.path << "]\n";

                if (++found >= 100) {
                    std::cout << "Result limit reached.\n";
                    return;
                }
            }
        }

        std::cout << "Scan complete. Candidates found: " << found << '\n';
    }

    bool dump_region(uintptr_t start,
                     size_t size,
                     const std::string& filename) const {
        constexpr size_t kMaxDumpSize = 16U * 1024U * 1024U;
        if (size == 0 || size > kMaxDumpSize || filename.empty()) {
            std::cerr << "Invalid dump size or filename (max 16 MiB).\n";
            return false;
        }

        std::vector<uint8_t> buffer(size);
        if (!read_memory(start, buffer.data(), size)) {
            std::cerr << "Failed to read requested region.\n";
            return false;
        }

        std::ofstream file(filename, std::ios::binary);
        if (!file) {
            std::cerr << "Cannot open output file: " << filename << '\n';
            return false;
        }

        file.write(reinterpret_cast<const char*>(buffer.data()),
                   static_cast<std::streamsize>(buffer.size()));
        if (!file) {
            std::cerr << "Failed while writing dump file.\n";
            return false;
        }

        std::cout << "Wrote " << size << " bytes to " << filename << '\n';
        return true;
    }

private:
    pid_t target_pid_{-1};
    int mem_fd_{-1};
    std::vector<MemoryRegion> regions_;

    static pid_t find_pid(const std::string& process_name) {
        DIR* dir = opendir("/proc");
        if (dir == nullptr) {
            return -1;
        }

        pid_t match = -1;
        struct dirent* entry = nullptr;

        while ((entry = readdir(dir)) != nullptr) {
            if (entry->d_name[0] < '0' || entry->d_name[0] > '9') {
                continue;
            }

            char* end = nullptr;
            const long parsed_pid = std::strtol(entry->d_name, &end, 10);
            if (end == entry->d_name || *end != '\0' || parsed_pid <= 0) {
                continue;
            }

            const std::string comm_path =
                "/proc/" + std::to_string(parsed_pid) + "/comm";
            std::ifstream comm_file(comm_path);
            std::string comm;
            if (!comm_file || !std::getline(comm_file, comm)) {
                continue;
            }

            if (comm == process_name) {
                match = static_cast<pid_t>(parsed_pid);
                break;
            }
            if (match == -1 &&
                comm.find(process_name) != std::string::npos) {
                match = static_cast<pid_t>(parsed_pid);
            }
        }

        closedir(dir);
        return match;
    }

    void parse_maps() {
        regions_.clear();

        const std::string maps_path =
            "/proc/" + std::to_string(target_pid_) + "/maps";
        std::ifstream maps_file(maps_path);
        if (!maps_file) {
            std::cerr << "Cannot read " << maps_path << '\n';
            return;
        }

        std::string line;
        while (std::getline(maps_file, line)) {
            unsigned long long start = 0;
            unsigned long long end = 0;
            unsigned long long offset = 0;
            unsigned long inode = 0;
            char perms[5]{};
            char device[32]{};
            char path[512]{};

            const int fields = std::sscanf(
                line.c_str(), "%llx-%llx %4s %llx %31s %lu %511[^\n]",
                &start, &end, perms, &offset, device, &inode, path);

            if (fields < 6 || end <= start) {
                continue;
            }

            MemoryRegion region;
            region.start = static_cast<uintptr_t>(start);
            region.end = static_cast<uintptr_t>(end);
            region.offset = static_cast<uintptr_t>(offset);
            std::strncpy(region.perms, perms, sizeof(region.perms) - 1);

            if (fields == 7) {
                region.path = path;
                const size_t first = region.path.find_first_not_of(" \t");
                if (first == std::string::npos) {
                    region.path.clear();
                } else if (first > 0) {
                    region.path.erase(0, first);
                }
            }

            regions_.push_back(std::move(region));
        }

        std::cout << "Loaded " << regions_.size()
                  << " memory mappings.\n";
    }
};
