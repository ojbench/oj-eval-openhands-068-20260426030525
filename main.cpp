


#include "allocator.hpp"
#include <iostream>
#include <vector>
#include <string>
#include <sstream>

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    
    std::size_t poolSize;
    std::cin >> poolSize;
    
    // 创建TLSF分配器
    TLSFAllocator allocator(poolSize);
    
    std::string command;
    std::vector<void*> allocatedPtrs;
    
    while (std::cin >> command) {
        if (command == "ALLOC") {
            std::size_t size;
            std::cin >> size;
            
            void* ptr = allocator.allocate(size);
            allocatedPtrs.push_back(ptr);
            
            if (ptr) {
                std::cout << "ALLOC " << size << " SUCCESS" << std::endl;
            } else {
                std::cout << "ALLOC " << size << " FAILED" << std::endl;
            }
        }
        else if (command == "FREE") {
            std::size_t index;
            std::cin >> index;
            
            if (index < allocatedPtrs.size() && allocatedPtrs[index]) {
                allocator.deallocate(allocatedPtrs[index]);
                allocatedPtrs[index] = nullptr;
                std::cout << "FREE " << index << " SUCCESS" << std::endl;
            } else {
                std::cout << "FREE " << index << " FAILED" << std::endl;
            }
        }
        else if (command == "INFO") {
            std::cout << "POOL_SIZE: " << allocator.getMemoryPoolSize() << std::endl;
            std::cout << "MAX_AVAILABLE: " << allocator.getMaxAvailableBlockSize() << std::endl;
        }
        else if (command == "EXIT") {
            break;
        }
    }
    
    return 0;
}

