find_package(Vulkan REQUIRED)

add_library(vma)

set(VMA_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
add_subdirectory(
    ${PROJECT_SOURCE_DIR}/thirdparty/VulkanMemoryAllocator
    ${PROJECT_SOURCE_DIR}/build/thirdparty/VulkanMemoryAllocator
)

target_link_libraries(vma PUBLIC GPUOpen::VulkanMemoryAllocator)
target_compile_options(vma PRIVATE -fPIC -Wno-nullability-completeness)
target_sources(vma PRIVATE vma.cpp)

target_link_libraries(graphics PUBLIC Vulkan::Vulkan)
target_link_libraries(graphics PRIVATE vma)

set_source_files_properties(
    vulkan.c vulkan_internal.c
    TARGET_DIRECTORY graphics
    PROPERTIES COMPILE_OPTIONS "-Wno-nullability-extension"
)
target_sources(graphics PRIVATE vulkan.c vulkan_internal.c)
