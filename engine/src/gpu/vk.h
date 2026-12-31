// The part of Vulkan 1.1 that the engine uses, written down after its specification, so that nothing has to be installed. The functions
// come from the driver at run time. tests/check_vk.cpp compares every structure with the official header.
#pragma once
#include <cstddef>
#include <cstdint>

#if defined(_WIN32)
#define MK_VK __stdcall
#else
#define MK_VK
#endif

namespace mk::vk {

using Flags = uint32_t; using Size = uint64_t; using Handle = uint64_t;  // Handle: of what is no pointer in the driver
struct InstanceT; struct PhysicalT; struct DeviceT; struct QueueT; struct CommandsT;
using Instance = InstanceT*; using Physical = PhysicalT*; using Device = DeviceT*; using Queue = QueueT*; using Commands = CommandsT*;
static_assert(sizeof(void*) == 8);

enum : int32_t { SUCCESS = 0, TIMEOUT = 2 };
enum Type : int32_t {
    APPLICATION = 0, INSTANCE_CREATE = 1, QUEUE_CREATE = 2, DEVICE_CREATE = 3, SUBMIT = 4, ALLOCATE = 5, FENCE_CREATE = 8, SEMAPHORE_CREATE = 9, QUERY_POOL_CREATE = 11, BUFFER_CREATE = 12, SHADER_CREATE = 16, STAGE_CREATE = 18,
    COMPUTE_CREATE = 29, LAYOUT_CREATE = 30, SET_LAYOUT_CREATE = 32, POOL_CREATE = 33, SET_ALLOCATE = 34, WRITE_SET = 35, COMMAND_POOL_CREATE = 39, COMMANDS_ALLOCATE = 40, COMMANDS_BEGIN = 42,
    MEMORY_BARRIER = 46, FEATURES_2 = 1000059000, MEMORY_2 = 1000059006, MEMORY_BUDGET = 1000237000, DOT_FEATURES = 1000280000, FOREIGN_BUFFER = 1000072000, FOREIGN = 1000178000, FOREIGN_NEEDS = 1000178001, PROPERTIES_2 = 1000059001, ALLOCATION_LIMITS = 1000168000, FOREIGN_ASK = 1000071002, FOREIGN_ANSWER = 1000071003,
};
struct Application { Type type = APPLICATION; const void* next = nullptr; const char* name; uint32_t version; const char* engine; uint32_t engine_version, api; };
struct InstanceCreate { Type type = INSTANCE_CREATE; const void* next = nullptr; Flags flags = 0; const Application* app; uint32_t layers = 0; const char* const* layer = nullptr; uint32_t extensions = 0; const char* const* extension = nullptr; };
struct QueueCreate { Type type = QUEUE_CREATE; const void* next = nullptr; Flags flags = 0; uint32_t family, count; const float* priority; };
struct DeviceCreate { Type type = DEVICE_CREATE; const void* next = nullptr; Flags flags = 0; uint32_t queues; const QueueCreate* queue; uint32_t layers = 0; const char* const* layer = nullptr; uint32_t extensions = 0; const char* const* extension = nullptr; const void* features = nullptr; };
struct Properties {  // the limits that are not used are left out
    uint32_t api, driver, vendor, device; int32_t kind; char name[256]; uint8_t rest0[48]; uint32_t max_range, max_push; uint8_t rest1[184]; uint32_t max_groups[3], max_invocations, max_group[3]; uint8_t rest2[80];
    Size buffer_alignment; uint8_t rest3[88]; float tick; uint8_t rest4[68]; Size atom; uint8_t rest5[24];
};
struct AllocationLimits { Type type = ALLOCATION_LIMITS; void* next = nullptr; uint32_t max_sets = 0; Size max_bytes = 0; };
struct Properties2 { Type type = PROPERTIES_2; void* next = nullptr; Properties properties; };
struct MemoryType { Flags flags; uint32_t heap; };
struct MemoryHeap { Size size; Flags flags; };
struct Memory { uint32_t types; MemoryType type[32]; uint32_t heaps; MemoryHeap heap[16]; };
struct Budget { Type type = MEMORY_BUDGET; void* next = nullptr; Size budget[16] = {}, usage[16] = {}; };
struct Memory2 { Type type = MEMORY_2; void* next = nullptr; Memory memory; };
struct DotFeatures { Type type = DOT_FEATURES; void* next = nullptr; uint32_t dot = 0; };
struct Features2 { Type type = FEATURES_2; void* next = nullptr; uint32_t features[55] = {}; };
struct QueueFamily { Flags flags; uint32_t count, tick_bits, grain[3]; };
struct Extension { char name[256]; uint32_t version; };
struct BufferCreate { Type type = BUFFER_CREATE; const void* next = nullptr; Flags flags = 0; Size size; Flags usage; int32_t sharing = 0; uint32_t families = 0; const uint32_t* family = nullptr; };
struct Needs { Size size, alignment; uint32_t types; };
struct Allocate { Type type = ALLOCATE; const void* next = nullptr; Size size; uint32_t kind; };
// VK_EXT_external_memory_host: memory of the PC that is there already. kind: 0x80
struct ForeignBuffer { Type type = FOREIGN_BUFFER; const void* next = nullptr; Flags kinds = 0x80; };
struct Foreign { Type type = FOREIGN; const void* next = nullptr; Flags kind = 0x80; void* at; };
struct ForeignAsk { Type type = FOREIGN_ASK; const void* next = nullptr; Flags flags = 0, usage, kind = 0x80; };
struct ForeignAnswer { Type type = FOREIGN_ANSWER; void* next = nullptr; Flags can = 0, again = 0, together = 0; };  // can: 4: it can be taken over
struct ForeignNeeds { Type type = FOREIGN_NEEDS; void* next = nullptr; uint32_t types = 0; };
using GetForeignNeeds = int32_t(MK_VK*)(Device, Flags, const void*, ForeignNeeds*);  // vkGetMemoryHostPointerPropertiesEXT
struct ShaderCreate { Type type = SHADER_CREATE; const void* next = nullptr; Flags flags = 0; size_t bytes; const uint32_t* words; };
struct Constant { uint32_t id, offset; size_t size; };
struct Constants { uint32_t count; const Constant* at; size_t bytes; const void* data; };
struct StageCreate { Type type = STAGE_CREATE; const void* next = nullptr; Flags flags = 0, stage = 0x20; Handle shader; const char* name = "main"; const Constants* constants; };
struct ComputeCreate { Type type = COMPUTE_CREATE; const void* next = nullptr; Flags flags = 0; StageCreate stage; Handle layout; Handle base = 0; int32_t base_index = -1; };
struct PushRange { Flags stages; uint32_t offset, size; };
struct LayoutCreate { Type type = LAYOUT_CREATE; const void* next = nullptr; Flags flags = 0; uint32_t sets; const Handle* set; uint32_t pushes; const PushRange* push; };
struct Binding { uint32_t binding; int32_t kind; uint32_t count; Flags stages; const Handle* samplers; };
struct SetLayoutCreate { Type type = SET_LAYOUT_CREATE; const void* next = nullptr; Flags flags = 0; uint32_t bindings; const Binding* binding; };
struct PoolSize { int32_t kind; uint32_t count; };
struct PoolCreate { Type type = POOL_CREATE; const void* next = nullptr; Flags flags = 0; uint32_t sets, sizes; const PoolSize* size; };
struct SetAllocate { Type type = SET_ALLOCATE; const void* next = nullptr; Handle pool; uint32_t count; const Handle* layout; };
struct BufferPart { Handle buffer; Size offset, range; };
struct WriteSet { Type type = WRITE_SET; const void* next = nullptr; Handle set; uint32_t binding, element = 0, count = 1; int32_t kind = 7; const void* image = nullptr; const BufferPart* buffer; const void* texel = nullptr; };
struct CommandPoolCreate { Type type = COMMAND_POOL_CREATE; const void* next = nullptr; Flags flags = 2; uint32_t family; };
struct CommandsAllocate { Type type = COMMANDS_ALLOCATE; const void* next = nullptr; Handle pool; int32_t level = 0; uint32_t count = 1; };
struct CommandsBegin { Type type = COMMANDS_BEGIN; const void* next = nullptr; Flags flags = 1; const void* inherit = nullptr; };
struct Barrier { Type type = MEMORY_BARRIER; const void* next = nullptr; Flags from, to; };
struct Copy { Size from, to, size; };
struct Submit { Type type = SUBMIT; const void* next = nullptr; uint32_t waits = 0; const Handle* wait = nullptr; const Flags* wait_at = nullptr; uint32_t count = 1; const Commands* commands; uint32_t signals = 0; const Handle* signal = nullptr; };
struct FenceCreate { Type type = FENCE_CREATE; const void* next = nullptr; Flags flags = 0; };
struct SemaphoreCreate { Type type = SEMAPHORE_CREATE; const void* next = nullptr; Flags flags = 0; };
struct QueryPoolCreate { Type type = QUERY_POOL_CREATE; const void* next = nullptr; Flags flags = 0; int32_t kind = 2; uint32_t count; Flags statistics = 0; };  // kind 2: points in time

using Any = void(MK_VK*)();
using GetInstanceProc = Any(MK_VK*)(Instance, const char*);
// name, result, arguments. The allocator argument (const void*) is always null.
#define MK_VK_GLOBAL(X) X(CreateInstance, int32_t, (const InstanceCreate*, const void*, Instance*))
#define MK_VK_INSTANCE(X) \
    X(DestroyInstance, void, (Instance, const void*)) X(EnumeratePhysicalDevices, int32_t, (Instance, uint32_t*, Physical*)) X(GetPhysicalDeviceProperties, void, (Physical, Properties*)) \
    X(GetPhysicalDeviceProperties2, void, (Physical, Properties2*)) X(GetPhysicalDeviceExternalBufferProperties, void, (Physical, const ForeignAsk*, ForeignAnswer*)) X(GetPhysicalDeviceMemoryProperties2, void, (Physical, Memory2*)) X(GetPhysicalDeviceQueueFamilyProperties, void, (Physical, uint32_t*, QueueFamily*)) \
    X(EnumerateDeviceExtensionProperties, int32_t, (Physical, const char*, uint32_t*, Extension*)) X(GetPhysicalDeviceFeatures2, void, (Physical, Features2*)) \
    X(CreateDevice, int32_t, (Physical, const DeviceCreate*, const void*, Device*)) X(GetDeviceProcAddr, Any, (Device, const char*))
#define MK_VK_DEVICE(X) \
    X(DestroyDevice, void, (Device, const void*)) X(DeviceWaitIdle, int32_t, (Device)) X(GetDeviceQueue, void, (Device, uint32_t, uint32_t, Queue*)) \
    X(CreateBuffer, int32_t, (Device, const BufferCreate*, const void*, Handle*)) X(DestroyBuffer, void, (Device, Handle, const void*)) X(GetBufferMemoryRequirements, void, (Device, Handle, Needs*)) \
    X(AllocateMemory, int32_t, (Device, const Allocate*, const void*, Handle*)) X(FreeMemory, void, (Device, Handle, const void*)) X(BindBufferMemory, int32_t, (Device, Handle, Handle, Size)) \
    X(MapMemory, int32_t, (Device, Handle, Size, Size, Flags, void**)) \
    X(CreateShaderModule, int32_t, (Device, const ShaderCreate*, const void*, Handle*)) X(DestroyShaderModule, void, (Device, Handle, const void*)) \
    X(CreateDescriptorSetLayout, int32_t, (Device, const SetLayoutCreate*, const void*, Handle*)) X(DestroyDescriptorSetLayout, void, (Device, Handle, const void*)) \
    X(CreatePipelineLayout, int32_t, (Device, const LayoutCreate*, const void*, Handle*)) X(DestroyPipelineLayout, void, (Device, Handle, const void*)) \
    X(CreateComputePipelines, int32_t, (Device, Handle, uint32_t, const ComputeCreate*, const void*, Handle*)) X(DestroyPipeline, void, (Device, Handle, const void*)) \
    X(CreateDescriptorPool, int32_t, (Device, const PoolCreate*, const void*, Handle*)) X(DestroyDescriptorPool, void, (Device, Handle, const void*)) \
    X(AllocateDescriptorSets, int32_t, (Device, const SetAllocate*, Handle*)) X(UpdateDescriptorSets, void, (Device, uint32_t, const WriteSet*, uint32_t, const void*)) \
    X(CreateCommandPool, int32_t, (Device, const CommandPoolCreate*, const void*, Handle*)) X(DestroyCommandPool, void, (Device, Handle, const void*)) \
    X(AllocateCommandBuffers, int32_t, (Device, const CommandsAllocate*, Commands*)) X(BeginCommandBuffer, int32_t, (Commands, const CommandsBegin*)) X(EndCommandBuffer, int32_t, (Commands)) \
    X(CmdBindPipeline, void, (Commands, int32_t, Handle)) X(CmdBindDescriptorSets, void, (Commands, int32_t, Handle, uint32_t, uint32_t, const Handle*, uint32_t, const uint32_t*)) \
    X(CmdPushConstants, void, (Commands, Handle, Flags, uint32_t, uint32_t, const void*)) X(CmdDispatch, void, (Commands, uint32_t, uint32_t, uint32_t)) \
    X(CmdPipelineBarrier, void, (Commands, Flags, Flags, Flags, uint32_t, const Barrier*, uint32_t, const void*, uint32_t, const void*)) X(CmdCopyBuffer, void, (Commands, Handle, Handle, uint32_t, const Copy*)) \
    X(QueueSubmit, int32_t, (Queue, uint32_t, const Submit*, Handle)) X(CreateFence, int32_t, (Device, const FenceCreate*, const void*, Handle*)) X(DestroyFence, void, (Device, Handle, const void*)) \
    X(CreateSemaphore, int32_t, (Device, const SemaphoreCreate*, const void*, Handle*)) X(DestroySemaphore, void, (Device, Handle, const void*)) \
    X(CreateQueryPool, int32_t, (Device, const QueryPoolCreate*, const void*, Handle*)) X(DestroyQueryPool, void, (Device, Handle, const void*)) X(CmdResetQueryPool, void, (Commands, Handle, uint32_t, uint32_t)) \
    X(CmdWriteTimestamp, void, (Commands, Flags, Handle, uint32_t)) X(GetQueryPoolResults, int32_t, (Device, Handle, uint32_t, uint32_t, size_t, void*, Size, Flags)) \
    X(ResetFences, int32_t, (Device, uint32_t, const Handle*)) X(WaitForFences, int32_t, (Device, uint32_t, const Handle*, uint32_t, uint64_t))
struct Functions {
#define MK_X(name, result, args) result(MK_VK* name) args = nullptr;
    MK_VK_GLOBAL(MK_X) MK_VK_INSTANCE(MK_X) MK_VK_DEVICE(MK_X)
#undef MK_X
};

}  // namespace mk::vk
