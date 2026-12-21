#pragma once
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace p8 {
// Lua exposes its entire allocation stream through its allocator hook. Keep addresses of blocks
// in a checkpoint reserved until it is replaced. No pointer leaves the process.
class LuaHeap {
    struct alignas(std::max_align_t) Block {
        Block *prev, *next;
        size_t size;
        bool pinned, live;
    };
    Block* head=nullptr;
    struct Entry { Block* block; size_t size; };
    unsigned char* image=nullptr;
    size_t count=0;

    void release(Block* b) {
        if (b->prev) b->prev->next=b->next;
        else head=b->next;
        if (b->next) b->next->prev=b->prev;
        b->live=false;
        if (!b->pinned) std::free(b);
    }
    void link(Block* b) {
        b->prev=nullptr;
        b->next=head;
        if (head) head->prev=b;
        head=b;
        b->live=true;
    }
public:
    LuaHeap()=default;
    LuaHeap(const LuaHeap&)=delete;
    LuaHeap& operator=(const LuaHeap&)=delete;
    static void* allocate(void* context,void* ptr,size_t,size_t size) {
        auto& heap=*static_cast<LuaHeap*>(context);
        Block* old=ptr ? static_cast<Block*>(ptr)-1 : nullptr;
        if (!size) {
            if (old) heap.release(old);
            return nullptr;
        }
        if (old && old->size>=size) return ptr;
        if (size>std::numeric_limits<size_t>::max()-sizeof(Block)) return nullptr;
        auto b=static_cast<Block*>(std::malloc(sizeof(Block)+size));
        if (!b) return nullptr;
        b->size=size;
        b->pinned=false;
        if (old) {
            std::memcpy(b+1,ptr,old->size);
            heap.release(old);
        }
        heap.link(b);
        return b+1;
    }

    void clear() {
        auto entries=reinterpret_cast<Entry*>(image);
        for (size_t i=0;i<count;++i) {
            auto b=entries[i].block;
            b->pinned=false;
            if (!b->live) std::free(b);
        }
        std::free(image);
        image=nullptr;
        count=0;
    }
    ~LuaHeap() { clear(); }

    bool save() {
        size_t bytes=0,n=0;
        for (auto b=head;b;b=b->next) {
            bytes+=sizeof(Entry)+b->size;
            ++n;
        }
        auto copy=static_cast<unsigned char*>(std::malloc(bytes));
        if (!copy) return false;
        clear();
        image=copy;
        count=n;
        auto entries=reinterpret_cast<Entry*>(image);
        auto data=image+n*sizeof(Entry);
        for (auto b=head;b;b=b->next) {
            b->pinned=true;
            *entries++={b,b->size};
            std::memcpy(data,b+1,b->size);
            data+=b->size;
        }
        return true;
    }
    void restore() {
        while (head) release(head);
        auto entries=reinterpret_cast<Entry*>(image);
        auto data=image+count*sizeof(Entry);
        for (size_t i=0;i<count;++i) {
            auto b=entries[i].block;
            std::memcpy(b+1,data,entries[i].size);
            data+=entries[i].size;
            link(b);
        }
    }
};
}
