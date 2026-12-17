#pragma once
#include <cstdint>

#pragma pack(push, 1)
namespace pts::prism {

class string_dyn_t // Size: 0x0020
{
public:
    char* m_string;       // 0x0008
    uint32_t m_size;      // 0x0010
    uint32_t m_capacity;  // 0x0014
    void* m_allocator;    // 0x0018

    virtual string_dyn_t* destructor(bool free);
    virtual void Function1();
    virtual const uint64_t allocate(uint64_t target);
    virtual void clear();
};
static_assert(sizeof(string_dyn_t) == 0x20);

class mem_tobj_t // Size: 0x00A8
{
public:
    char pad_0000[56];        // 0x0000
    string_dyn_t m_file_path; // 0x0038
    char pad_0058[80];        // 0x0058
};
static_assert(sizeof(mem_tobj_t) == 0xA8);

template <typename T = void>
class list_node_t // Size: 0x0018
{
public:
    list_node_t* m_next;     // 0x0000
    list_node_t* m_previous; // 0x0008
    T* m_item;               // 0x0010
};
static_assert(sizeof(list_node_t<>) == 0x18);

} // namespace pts::prism
#pragma pack(pop)
