# SDL 3.4.18 checks heap capacity one table at a time. A draw can overflow a table or switch heaps after an earlier
# root table has already been bound. Reserve the entire draw before binding any table, and rebind after a switch.
set(_spot_sdl_d3d12 "${sdl3_SOURCE_DIR}/src/gpu/d3d12/SDL_gpu_d3d12.c")
file(READ "${_spot_sdl_d3d12}" _spot_sdl_source)
set(_spot_sdl_anchor [=[    D3D12GraphicsPipeline *graphicsPipeline = commandBuffer->currentGraphicsPipeline;

    /* Acquire GPU descriptor heaps if we haven't yet */]=])
set(_spot_sdl_replacement [=[    D3D12GraphicsPipeline *graphicsPipeline = commandBuffer->currentGraphicsPipeline;

    /* Spot: reserve all descriptor tables for this draw before binding any of them. */
    if (commandBuffer->gpuDescriptorHeaps[0] != NULL) {
        const Uint32 samplers = graphicsPipeline->header.num_vertex_samplers + graphicsPipeline->header.num_fragment_samplers;
        const Uint32 views = samplers + graphicsPipeline->header.num_vertex_storage_textures +
            graphicsPipeline->header.num_fragment_storage_textures + graphicsPipeline->header.num_vertex_storage_buffers +
            graphicsPipeline->header.num_fragment_storage_buffers;
        D3D12DescriptorHeap *viewHeap = commandBuffer->gpuDescriptorHeaps[0];
        D3D12DescriptorHeap *samplerHeap = commandBuffer->gpuDescriptorHeaps[1];
        if (views > viewHeap->maxDescriptors - viewHeap->currentDescriptorIndex ||
            samplers > samplerHeap->maxDescriptors - samplerHeap->currentDescriptorIndex) {
            D3D12_INTERNAL_SetGPUDescriptorHeaps(commandBuffer);
            commandBuffer->needVertexSamplerBind = true;
            commandBuffer->needVertexStorageTextureBind = true;
            commandBuffer->needVertexStorageBufferBind = true;
            commandBuffer->needFragmentSamplerBind = true;
            commandBuffer->needFragmentStorageTextureBind = true;
            commandBuffer->needFragmentStorageBufferBind = true;
        }
    }

    /* Acquire GPU descriptor heaps if we haven't yet */]=])
string(FIND "${_spot_sdl_source}" "/* Spot: reserve all descriptor tables" _spot_sdl_patched)
if(_spot_sdl_patched EQUAL -1)
    string(FIND "${_spot_sdl_source}" "${_spot_sdl_anchor}" _spot_sdl_found)
    if(_spot_sdl_found EQUAL -1)
        message(FATAL_ERROR "SDL D3D12 descriptor patch needs review for this SDL version")
    endif()
    string(REPLACE "${_spot_sdl_anchor}" "${_spot_sdl_replacement}" _spot_sdl_source "${_spot_sdl_source}")
    file(WRITE "${_spot_sdl_d3d12}" "${_spot_sdl_source}")
endif()
