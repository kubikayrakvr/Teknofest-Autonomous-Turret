#include <iostream>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <cstring>
#include <nlohmann/json.hpp>

using json = nlohmann::json;

struct BalloonData {
    int id;
    std::string color;
    int x1, y1, x2, y2;
};

int main() {
    // Open shared memory
    int fd = shm_open("BalloonTrackingData", O_RDONLY, 0666);
    if (fd == -1) {
        std::cerr << "Failed to open shared memory (errno: " << errno << ")" << std::endl;
        return 1;
    }

    // Map shared memory
    void* ptr = mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, 0);
    if (ptr == MAP_FAILED) {
        std::cerr << "Failed to map memory" << std::endl;
        close(fd);
        return 1;
    }

    while (true) {
        // Read data length (first 4 bytes)
        uint32_t json_len = 0;
        memcpy(&json_len, ptr, sizeof(uint32_t));
        
        // Only try to parse if we have valid data
        if (json_len > 0 && json_len < 4096 - 4) {
            // Read JSON string
            char* json_str = (char*)ptr + 4;
            std::string json_data(json_str, json_len);

            try {
                auto data = json::parse(json_data);
                
                if (data.contains("balloons")) {
                    for (const auto& balloon : data["balloons"]) {
                        BalloonData bd;
                        bd.id = balloon["id"].get<int>();
                        bd.color = balloon["color"].get<std::string>();
                        bd.x1 = balloon["x1"].get<int>();
                        bd.y1 = balloon["y1"].get<int>();
                        bd.x2 = balloon["x2"].get<int>();
                        bd.y2 = balloon["y2"].get<int>();
                        
                        std::cout << "Balloon ID: " << bd.id 
                                  << " Color: " << bd.color
                                  << " Box: (" << bd.x1 << "," << bd.y1 << ")-("
                                  << bd.x2 << "," << bd.y2 << ")\n";
                    }
                }
            } catch (const std::exception& e) {
                std::cerr << "JSON error: " << e.what() << std::endl;
            }
        } else {
            // No valid data yet
            usleep(10000); // Sleep 10ms to prevent busy waiting
        }
    }
    
    munmap(ptr, 4096);
    close(fd);
    return 0;
}