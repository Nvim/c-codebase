#ifndef RENDERER_H
#define RENDERER_H

#include "buffered_buffer.h"
#include "transfer_queue.h"
#include <engine/render_interface.h>

#include <core/math.h>
#include <graphics/graphics.h>

POOL_DEFINE_TYPE(camera_2d_props, camera_2d_pool)

typedef struct camera_2d_matrices {
	mat4 view_from_world; // view
	mat4 clip_from_view;  // projection
} camera_2d_matrices;

typedef struct renderer_uniform_data {
	// gpu_device_address camera_matrices;
	mat4 view_from_world;
	mat4 clip_from_view;
	gpu_device_address draw_items;
	float time;
} renderer_uniform_data;

typedef struct render_pass {
	uint32_t index;
	string name;
	renderer_uniform_data uniform;
	uint32_t first_instance;
	uint32_t draw_count;
	gpu_image_view render_target;
	gpu_image_extent render_target_extent;
	// pipeline, viewport & scissor things?
} render_pass;

typedef struct internal_draw_item {
	vec2 pos;
	vec2 size;
	vec2 uv0;
	vec2 uv1;
	vec4 color;
	int texture_index;
	int sampler_index;
	renderer_coordinate_space space;
} internal_draw_item;

ARRAY_DEFINE_TYPE(internal_draw_item, internal_draw_item_array)

typedef struct font_atlas_info {
	vec2 glyph_size;
	uint8_t first_char;
	uint8_t last_char;
	uint8_t pad_x;
	uint8_t pad_y;
} font_atlas_info;

typedef struct renderer_texture {
	gpu_image img;
	gpu_image_view view;
	uint32_t shader_idx;
	vec2 size;
	vec2 sprite_count; // number of sprites in the atlas
	uint32_t current_sprite;
} renderer_texture;

POOL_DEFINE_TYPE(renderer_texture, renderer_texture_pool)

// Unwrap texture from public API for internal use
static inline renderer_texture_pool_handle
renderer_texture_handlde_unwrap(texture_handle h) {
	return (renderer_texture_pool_handle){.raw_handle = h.handle};
}

// Wrap texture for public API
static inline texture_handle
renderer_texture_handle_wrap(renderer_texture_pool_handle h) {
	return (texture_handle){.handle = h.raw_handle};
}

typedef struct renderer {
	arena_t* arena;		  // permanent allocs
	arena_t* frame_arena; // frame allocs

	gpu_api* gpu;
	gpu_pipeline pipeline;
	transfer_queue* transfer_queue;
	gpu_buffer quad_index_buffer;
	buffered_buffer draw_buffer;	// gpu_indirect_draw_command
	buffered_buffer gpu_draw_items; // internal_draw_item
	internal_draw_item_array cpu_draw_items;
	buffered_buffer uniform_buffer; // renderer_uniform_data

	// TODO: safe array with bounds checking
	camera_2d_matrices camera_matrices[RENDERER_MAX_CAMERAS];
	camera_2d_pool cameras;
	camera_2d_handle default_camera_handle;
	gpu_image_extent logical_resolution;
	float scale;

	renderer_texture_pool textures;

	// Text rendering things:
	gpu_image font_atlas;
	gpu_image_view font_atlas_texture;
	gpu_image_extent font_atlas_size;
	gpu_sampler font_sampler;
	uint32_t font_atlas_binding;
	uint32_t font_sampler_binding;
	font_atlas_info font_atlas_info;

	/**
	 * If false, device doesn't have (enough) unified memory and we must upload
	 * data with staging buffers and transfer commands.
	 * If true, use CPU-mapped unified memory for quick uploads with memcpy.
	 */
	bool use_uma;

	gpu_frame* cur_frame;
	uint32_t draw_count; // Draws for current frame. Reset every frame
	render_pass cur_pass;
} renderer;

typedef struct renderer_texture_ci {
	string name;
	gpu_image_type type;
	gpu_image_data_payload data;
	vec2 sprite_count;		 // number of sprites in the atlas
	uint32_t current_sprite; // index of sprite to use on load
} renderer_texture_ci;

typedef struct renderer_buffer_ci {
	gpu_buffer_usage usage;
} renderer_buffer_ci;

/* *******************************[ RENDERER ]******************************* */
renderer* renderer_init(arena_t* arena, arena_t* frame_arena, arena_t* scratch,
						gpu_api* gpu, gpu_image_extent logical_resolution);

bool renderer_shutdown(renderer* renderer);

/* == Frame flow == */

// begin gpu frame
bool renderer_begin_frame(renderer* renderer);

// wether we should skip drawing this frame
bool renderer_should_draw(renderer* renderer);

// begin renderpass (cmd_begin_rendering);
bool renderer_begin_pass(renderer* renderer, camera_2d_handle camera);

// end renderpass (cmd_end_rendering);
bool renderer_end_pass(renderer* renderer);

// submit & present gpu frame
bool renderer_end_frame(renderer* renderer);

/* == Draw Commands == */
void renderer_draw_quad(renderer* renderer, vec2 position, vec3 color,
						vec2 scale);

bool renderer_draw(renderer* renderer, renderer_draw_item_array draw_items,
				   uint64_t draw_count);

bool renderer_draw_ui(renderer* renderer, renderer_ui_item_array items,
					  uint64_t draw_count);

/* == Resource creation == */
renderer_texture_pool_handle renderer_create_texture(renderer* renderer,
													 renderer_texture_ci* ci);

bool renderer_texture_set_sprite(renderer* renderer,
								 renderer_texture_pool_handle handle,
								 uint32_t sprite_index);

void renderer_destroy_texture(renderer* renderer,
							  renderer_texture_pool_handle handle);

#endif // !RENDERER_H
