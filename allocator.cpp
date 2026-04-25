

#include "allocator.hpp"
#include <cstdlib>
#include <algorithm>
#include <climits>

TLSFAllocator::TLSFAllocator(std::size_t memoryPoolSize) : memoryPool(nullptr), poolSize(memoryPoolSize) {
    // 初始化位图
    index.fliBitmap = 0;
    for (int i = 0; i < FLI_SIZE; ++i) {
        index.sliBitmaps[i] = 0;
        for (int j = 0; j < SLI_SIZE; ++j) {
            index.freeLists[i][j] = nullptr;
        }
    }
    
    initializeMemoryPool(memoryPoolSize);
}

TLSFAllocator::~TLSFAllocator() {
    if (memoryPool) {
        std::free(memoryPool);
        memoryPool = nullptr;
    }
}

void TLSFAllocator::initializeMemoryPool(std::size_t size) {
    if (memoryPool) {
        std::free(memoryPool);
    }
    
    // 分配内存池，按对齐要求分配
    std::size_t alignedSize = alignSize(size);
    memoryPool = std::aligned_alloc(ALIGNMENT, alignedSize);
    
    if (!memoryPool) {
        throw std::bad_alloc();
    }
    
    poolSize = alignedSize;
    
    // 创建初始的空闲块
    TLSFAllocator::FreeBlock* initialBlock = static_cast<TLSFAllocator::FreeBlock*>(memoryPool);
    initialBlock->size = poolSize;
    initialBlock->isFree = true;
    initialBlock->prevPhysBlock = nullptr;
    initialBlock->nextPhysBlock = nullptr;
    initialBlock->prevFree = nullptr;
    initialBlock->nextFree = nullptr;
    
    // 将初始块插入到空闲列表中
    insertFreeBlock(initialBlock);
}

void* TLSFAllocator::allocate(std::size_t size) {
    if (size == 0) {
        return nullptr;
    }
    
    // 对齐大小并加上头部大小
    std::size_t totalSize = alignSize(size + sizeof(TLSFAllocator::BlockHeader));
    
    // 找到合适的块
    TLSFAllocator::FreeBlock* block = findSuitableBlock(totalSize);
    if (!block) {
        return nullptr; // 内存不足
    }
    
    // 从空闲列表中移除
    removeFreeBlock(block);
    
    // 如果块太大，进行分割
    if (block->size >= totalSize + MIN_BLOCK_SIZE) {
        splitBlock(block, totalSize);
    }
    
    // 标记为已使用
    block->isFree = false;
    
    return getDataPointer(block);
}

void TLSFAllocator::deallocate(void* ptr) {
    if (!ptr) {
        return;
    }
    
    BlockHeader* header = getBlockHeader(ptr);
    if (!header || header->isFree) {
        return; // 无效指针或已经释放
    }
    
    TLSFAllocator::FreeBlock* block = static_cast<TLSFAllocator::FreeBlock*>(header);
    block->isFree = true;
    
    // 合并相邻的空闲块
    mergeAdjacentFreeBlocks(block);
    
    // 插入到空闲列表
    insertFreeBlock(block);
}

void* TLSFAllocator::getMemoryPoolStart() const {
    return memoryPool;
}

std::size_t TLSFAllocator::getMemoryPoolSize() const {
    return poolSize;
}

std::size_t TLSFAllocator::getMaxAvailableBlockSize() const {
    std::size_t maxSize = 0;
    
    // 遍历所有空闲列表，找到最大的块
    for (int fli = 0; fli < FLI_SIZE; ++fli) {
        if (!(index.fliBitmap & (1U << fli))) {
            continue;
        }
        
        for (int sli = 0; sli < SLI_SIZE; ++sli) {
            if (!(index.sliBitmaps[fli] & (1U << sli))) {
                continue;
            }
            
            TLSFAllocator::FreeBlock* block = index.freeLists[fli][sli];
            while (block) {
                if (block->isFree && block->size > maxSize) {
                    maxSize = block->size;
                }
                block = block->nextFree;
            }
        }
    }
    
    return maxSize > sizeof(TLSFAllocator::BlockHeader) ? maxSize - sizeof(TLSFAllocator::BlockHeader) : 0;
}

void TLSFAllocator::mappingFunction(std::size_t size, int& fli, int& sli) {
    if (size < MIN_BLOCK_SIZE) {
        size = MIN_BLOCK_SIZE;
    }
    
    // 计算 FLI: floor(log2(size))
    fli = 0;
    std::size_t temp = size;
    while (temp >>= 1) {
        fli++;
    }
    
    // 计算 SLI
    std::size_t flBase = 1U << fli;
    std::size_t remainder = size - flBase;
    
    // 计算当前FLI下的分割数量
    int divisions = std::min(1 << SLI_BITS, static_cast<int>(flBase));
    
    if (divisions > 0) {
        sli = (remainder * divisions) / flBase;
    } else {
        sli = 0;
    }
    
    // 确保索引在有效范围内
    if (fli >= FLI_SIZE) {
        fli = FLI_SIZE - 1;
        sli = SLI_SIZE - 1;
    }
    if (sli >= SLI_SIZE) {
        sli = SLI_SIZE - 1;
    }
}

TLSFAllocator::FreeBlock* TLSFAllocator::findSuitableBlock(std::size_t size) {
    int fli, sli;
    mappingFunction(size, fli, sli);
    
    // 首先在当前FLI和SLI中查找
    for (int currentFli = fli; currentFli < FLI_SIZE; ++currentFli) {
        int startSli = (currentFli == fli) ? sli : 0;
        
        for (int currentSli = startSli; currentSli < SLI_SIZE; ++currentSli) {
            if (index.freeLists[currentFli][currentSli]) {
                TLSFAllocator::FreeBlock* block = index.freeLists[currentFli][currentSli];
                while (block) {
                    if (block->size >= size) {
                        return block;
                    }
                    block = block->nextFree;
                }
            }
        }
    }
    
    return nullptr; // 没有找到合适的块
}

void TLSFAllocator::insertFreeBlock(TLSFAllocator::FreeBlock* block) {
    int fli, sli;
    mappingFunction(block->size, fli, sli);
    
    // 插入到链表头部
    block->prevFree = nullptr;
    block->nextFree = index.freeLists[fli][sli];
    
    if (index.freeLists[fli][sli]) {
        index.freeLists[fli][sli]->prevFree = block;
    }
    
    index.freeLists[fli][sli] = block;
    
    // 更新位图
    setFliBit(fli);
    setSliBit(fli, sli);
}

void TLSFAllocator::removeFreeBlock(TLSFAllocator::FreeBlock* block) {
    int fli, sli;
    mappingFunction(block->size, fli, sli);
    
    // 从链表中移除
    if (block->prevFree) {
        block->prevFree->nextFree = block->nextFree;
    } else {
        index.freeLists[fli][sli] = block->nextFree;
    }
    
    if (block->nextFree) {
        block->nextFree->prevFree = block->prevFree;
    }
    
    block->prevFree = nullptr;
    block->nextFree = nullptr;
    
    // 更新位图
    if (!index.freeLists[fli][sli]) {
        clearSliBit(fli, sli);
        if (index.sliBitmaps[fli] == 0) {
            clearFliBit(fli);
        }
    }
}

void TLSFAllocator::splitBlock(TLSFAllocator::FreeBlock* block, std::size_t size) {
    std::size_t remainingSize = block->size - size;
    
    if (remainingSize < MIN_BLOCK_SIZE) {
        return; // 剩余部分太小，不分割
    }
    
    // 创建新的空闲块
    TLSFAllocator::FreeBlock* newBlock = reinterpret_cast<TLSFAllocator::FreeBlock*>(
        reinterpret_cast<char*>(block) + size
    );
    
    newBlock->size = remainingSize;
    newBlock->isFree = true;
    newBlock->prevPhysBlock = block;
    newBlock->nextPhysBlock = block->nextPhysBlock;
    newBlock->prevFree = nullptr;
    newBlock->nextFree = nullptr;
    
    // 更新原块
    block->size = size;
    if (block->nextPhysBlock) {
        block->nextPhysBlock->prevPhysBlock = newBlock;
    }
    block->nextPhysBlock = newBlock;
    
    // 将新块插入到空闲列表
    insertFreeBlock(newBlock);
}

void TLSFAllocator::mergeAdjacentFreeBlocks(TLSFAllocator::FreeBlock* block) {
    // 合并前一个块
    if (block->prevPhysBlock && block->prevPhysBlock->isFree) {
        TLSFAllocator::FreeBlock* prevBlock = static_cast<TLSFAllocator::FreeBlock*>(block->prevPhysBlock);
        
        // 从空闲列表中移除前一个块
        removeFreeBlock(prevBlock);
        
        // 合并
        prevBlock->size += block->size;
        prevBlock->nextPhysBlock = block->nextPhysBlock;
        
        if (block->nextPhysBlock) {
            block->nextPhysBlock->prevPhysBlock = prevBlock;
        }
        
        block = prevBlock;
    }
    
    // 合并后一个块
    if (block->nextPhysBlock && block->nextPhysBlock->isFree) {
        TLSFAllocator::FreeBlock* nextBlock = static_cast<TLSFAllocator::FreeBlock*>(block->nextPhysBlock);
        
        // 从空闲列表中移除后一个块
        removeFreeBlock(nextBlock);
        
        // 合并
        block->size += nextBlock->size;
        block->nextPhysBlock = nextBlock->nextPhysBlock;
        
        if (nextBlock->nextPhysBlock) {
            nextBlock->nextPhysBlock->prevPhysBlock = block;
        }
    }
}

int TLSFAllocator::findFirstSetBit(std::uint32_t bitmap) const {
    if (bitmap == 0) return -1;
    
    // 使用内置函数找到第一个设置的位
    return __builtin_ctz(bitmap);
}

int TLSFAllocator::findFirstSetBit(std::uint16_t bitmap) const {
    if (bitmap == 0) return -1;
    
    // 使用内置函数找到第一个设置的位
    return __builtin_ctz(bitmap);
}

void TLSFAllocator::setFliBit(int fli) {
    index.fliBitmap |= (1U << fli);
}

void TLSFAllocator::clearFliBit(int fli) {
    index.fliBitmap &= ~(1U << fli);
}

void TLSFAllocator::setSliBit(int fli, int sli) {
    index.sliBitmaps[fli] |= (1U << sli);
}

void TLSFAllocator::clearSliBit(int fli, int sli) {
    index.sliBitmaps[fli] &= ~(1U << sli);
}

TLSFAllocator::BlockHeader* TLSFAllocator::getBlockHeader(void* ptr) const {
    if (!ptr || ptr < memoryPool || ptr >= static_cast<char*>(memoryPool) + poolSize) {
        return nullptr;
    }
    
    return static_cast<TLSFAllocator::BlockHeader*>(static_cast<void*>(
        static_cast<char*>(ptr) - sizeof(TLSFAllocator::BlockHeader)
    ));
}

void* TLSFAllocator::getDataPointer(TLSFAllocator::BlockHeader* header) const {
    return static_cast<void*>(
        static_cast<char*>(static_cast<void*>(header)) + sizeof(TLSFAllocator::BlockHeader)
    );
}

std::size_t TLSFAllocator::alignSize(std::size_t size) const {
    return (size + ALIGNMENT - 1) & ~(ALIGNMENT - 1);
}

