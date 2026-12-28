#include "engine.h"

#include "camera_2d.h"
#include "renderer.h"
#include "strings/path.h"

#include <engine/engine_api.h>
#include <engine/game_api.h>
#include <engine/input.h>

#include <allocators/arena.h>
#include <filesystem/filesystem.h>
#include <graphics/graphics.h>
#include <loaders/json_loader.h>
#include <loaders/qoi_loader.h>

#include <dlfcn.h>
#include <string.h>

#define MAX_FRAMETIME_S 0.33

typedef void (*PFN_game_get_functions)(game_api* out);

typedef struct engine_timer {
	// double render_target_frametime_s; // from config
	double game_timestep_s;

	// runtime state
	uint64_t current_frame;
	double previous_time_s;
	double current_time_s;

	double frame_time_s;
	double frame_accumulator_s;
} engine_timer;

void engine_timer_update(engine_timer* t) {
	double new_time_s = platform_get_time_s();
	t->frame_time_s = new_time_s - t->current_time_s;
	t->previous_time_s = t->current_time_s;
	t->current_time_s = new_time_s;
	t->frame_accumulator_s += MIN(t->frame_time_s, MAX_FRAMETIME_S);
}

struct engine_state {
	bool init;
	bool running;
	engine_timer timer;

	bool game_loaded;
	void* game_dll_handle;
	game_api game_funcs;

	engine_api engine_funcs;
	window_t* window;
	engine_config config;

	arena_t* engine_arena;
	arena_t* frame_arena;
	arena_t* game_arena;

	gpu_api gpu;
	renderer* renderer;
};

engine_state* _state = NULL;

static string _engine_get_version(void) { return str("0.0.1"); }

static PFN_game_get_functions _resolve_game_functions(void* dll_handle) {
	PFN_game_get_functions get_functions = NULL;
	char* error;
	dlerror();

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
	get_functions =
		(PFN_game_get_functions)dlsym(dll_handle, "game_get_functions");
#pragma GCC diagnostic pop

	if ((error = dlerror()) != NULL) {
		LOG_ERR("couldn't load game DLL functions: %s", error);
		return NULL;
	}

	return get_functions;
}

static bool _load_game_dll(void** handle, game_api* out) {
	*handle = dlopen("./libgame.so", RTLD_LAZY);
	if (!*handle) {
		LOG_ERR("couldn't load game DLL: %s", dlerror());
		return false;
	}

	PFN_game_get_functions get_functions = _resolve_game_functions(*handle);
	if (get_functions == NULL) {
		LOG_ERR("couldn't load game DLL functions");
		return false;
	}

	get_functions(out);
	return true;
}

static bool _unload_game_dll(void* handle) {
	if (dlclose(handle) < 0) {
		LOG_ERR("couldn't close game DLL: %s", dlerror());
		return false;
	}
	return true;
}

// TODO: sizes
static bool _create_state_and_arenas(engine_config* config) {
	arena_create_info arena_ci = {0};
	{
		arena_ci.initial_size =
			MIN(config->max_engine_memory_bytes, 1 * MEMORY_MIB);
		arena_ci.max_size = config->max_engine_memory_bytes;
		arena_ci.alignment = 8;
		arena_ci.flags = ARENA_GROWING;
	}
	arena_t* engine_arena = arena_create_from_config(arena_ci);
	arena_t* frame_arena = arena_create_from_config(arena_ci);

	{
		arena_ci.initial_size =
			MIN(config->max_game_memory_bytes, 1 * MEMORY_MIB);
		arena_ci.max_size = config->max_game_memory_bytes;
	}
	arena_t* game_arena = arena_create_from_config(arena_ci);

	if (!engine_arena || !game_arena || !frame_arena) { return false; }

	_state = arena_push_z(engine_arena, engine_state);
	if (!_state) { return false; }

	_state->engine_arena = engine_arena;
	_state->game_arena = game_arena;
	_state->frame_arena = frame_arena;

	return true;
}

camera_2d_handle engine_camera_create(camera_2d_props props) {
	return camera_2d_create(_state->renderer, props);
}

camera_2d_props engine_camera_get_props(camera_2d_handle handle) {
	return camera_2d_get_props(_state->renderer, handle);
}

void engine_camera_update(camera_2d_handle handle, camera_2d_props props) {
	camera_2d_update(_state->renderer, handle, props);
}

camera_2d_handle engine_camera_get_default(void) {
	return _state->renderer->default_camera_handle;
}

typedef struct texture_atlas_json {
	string file_name;
	vec2 sprite_count;
	uint32_t first_sprite; // optional, defaults to 0
} texture_atlas_json;

static bool _parse_texture_atlas(texture_atlas_json* out, path atlas_path,
								 scratch_arena scratch) {
	json_node* node = load_json(_state->frame_arena, scratch.arena, atlas_path);
	if (node->value_type != JSON_VALUE_OBJECT) {
		LOG_ERR("invalid json: expected object but got something else");
		return false;
	}

	/* [NOTE]: json parser holds only doubles, need to cast double -> float
	 * for vec2
	 */
	double x = 0;
	double y = 0;
	double first_sprite = 0;
	string image_file_name;
	json_object sprite_count_obj;

	json_get_result get =
		json_get_string(node->value.object, &image_file_name, str("file"));
	if (get != JSON_GET_VALID) {
		LOG_ERR("couldn't get 'file' in atlas: %d", get);
		return false;
	}

	get = json_get_object(node->value.object, &sprite_count_obj,
						  str("sprite_count"));
	if (get != JSON_GET_VALID) {
		LOG_ERR("couldn't get 'sprite_count' in atlas: %d", get);
		return false;
	}

	get = json_get_number_check(sprite_count_obj, &x, str("x"), 1, 1024);
	if (get != JSON_GET_VALID) {
		LOG_ERR("couldn't get 'sprite_count.x' in atlas: %d", get);
		return false;
	}

	get = json_get_number_check(sprite_count_obj, &y, str("y"), 1, 1024);
	if (get != JSON_GET_VALID) {
		LOG_ERR("couldn't get 'sprite_count.y' in atlas: %d", get);
		return false;
	}

	// [NOTE]: first_sprite is the only optional field
	get = json_get_number_check(node->value.object, &first_sprite,
								str("first_sprite"), 0, x * y - 1);
	if (get > JSON_GET_VALID) {
		LOG_ERR("couldn't get 'first_sprite' in atlas: %d", get);
		return false;
	}

	out->sprite_count = (vec2){{x, y}};
	out->first_sprite = first_sprite;
	out->file_name = image_file_name;

	return true;
}

texture_handle engine_texture_create(path path) {
	texture_handle ret = (texture_handle){0};
	renderer* renderer = _state->renderer;

	scratch_arena scratch;
	ASSERT(arena_get_scratch(NULL, &scratch));

	string ext;
	if (!path_get_extension(path, &ext)) {
		LOG_ERR("couldn't get image file type");
		return ret;
	}

	bool is_atlas = string_compare(str("atlas"), ext);
	ASSERT(is_atlas);

	if (!is_atlas && !string_compare(str("qoi"), ext)) {
		LOG_ERR("unsupported image file type");
		return ret;
	}

	string base_path = str("game_assets");
	string full_path;
	if (!path_join(_state->frame_arena, scratch.arena, base_path, path,
				   &full_path)) {
		LOG_ERR("couldn't create texture path");
		arena_clear_scratch(scratch);
		return ret;
	}

	texture_atlas_json atlas_info = {0};
	atlas_info.sprite_count = (vec2){{1, 1}};
	if (is_atlas) {

		if (!_parse_texture_atlas(&atlas_info, full_path, scratch)) {
			LOG_ERR("couldn't parse atlas file");
			arena_clear_scratch(scratch);
			return ret;
		}

		// Recreate full path based on actual image file
		if (!path_join(_state->frame_arena, scratch.arena, base_path,
					   atlas_info.file_name, &full_path)) {
			LOG_ERR("couldn't create texture path from atlas file");
			arena_clear_scratch(scratch);
			return ret;
		}
	}

	image_read_result img_read =
		load_qoi(_state->frame_arena, scratch.arena, full_path, false);
	if (!img_read.ok) {
		LOG_ERR("couldn't load image from file");
		arena_clear_scratch(scratch);
		return (texture_handle){0};
	}

	string name;
	if (!path_get_filename(path, &name)) { name = str("unnamed texture"); }

	renderer_texture_ci ci = {0};
	{
		ci.name = name;
		ci.type = GPU_IMAGE_TYPE_2D;
		ci.sprite_count = atlas_info.sprite_count;
		ci.current_sprite = atlas_info.first_sprite;
		ci.data = (gpu_image_data_payload){
			.width = img_read.width,
			.height = img_read.height,
			.data =
				(gpu_data_payload){
					.data_format = GPU_DATA_ARRAY,
					.data.array = img_read.bytes,
					.dst_offset = 0,
				},
		};
	}

	renderer_texture_pool_handle h = renderer_create_texture(renderer, &ci);
	arena_clear_scratch(scratch);
	return renderer_texture_handle_wrap(h);
}

bool engine_texture_set_sprite(texture_handle handle, uint32_t sprite_index) {
	renderer_texture_pool_handle h = renderer_texture_handlde_unwrap(handle);
	return renderer_texture_set_sprite(_state->renderer, h, sprite_index);
}

void engine_texture_destroy(texture_handle handle) {
	renderer_texture_pool_handle h = renderer_texture_handlde_unwrap(handle);
	renderer_destroy_texture(_state->renderer, h);
}

static bool _load_game(void) {
	_state->engine_funcs = (engine_api){
		.get_version = _engine_get_version,
		.get_input_state = engine_input_get_state,
		.camera_create = engine_camera_create,
		.camera_get_default = engine_camera_get_default,
		.camera_get = engine_camera_get_props,
		.camera_update = engine_camera_update,
		.texture_create = engine_texture_create,
		.texture_set_sprite = engine_texture_set_sprite,
		.texture_destroy = engine_texture_destroy,
	};

	if (!_load_game_dll(&_state->game_dll_handle, &_state->game_funcs)) {
		return false;
	}

	LOG_INFO("Game library v" STR_FMT " loaded",
			 STR_FMT_ARGS(_state->game_funcs.game_get_version()));

	_state->game_loaded = true;
	return true;
}

static bool _init_gpu(void) {
	gpu_api_config gpu_ci = {0};
	{
		gpu_ci.app_name = "todo";
		gpu_ci.frames_in_flight = 1;
		gpu_ci.target_image_format = IMAGE_FORMAT_RGBA_SRGB;
		gpu_ci.type = GRAPHICS_API_VULKAN;
		gpu_ci.present_mode = GPU_PRESENT_MODE_VSYNC;
		// TODO: config limits
	}

	scratch_arena scratch = {0};
	if (!arena_get_scratch(NULL, &scratch)) { return false; }

	if (!gpu_create_api(gpu_ci, &_state->gpu)) { return false; }
	_state->gpu.initialize(&_state->gpu, _state->window, _state->engine_arena,
						   scratch.arena);

	arena_clear_scratch(scratch);

	return _state->gpu.is_init;
}

static bool _destroy_state_and_arenas(void) {
	if (!_state->init) { return false; }
	if (_state->running) {
		LOG_ERR("can't destroy arenas while game is running");
		return false;
	}

	if (_state->game_arena) { arena_destroy(_state->game_arena); }
	if (_state->frame_arena) { arena_destroy(_state->frame_arena); }
	if (_state->engine_arena) { arena_destroy(_state->engine_arena); }

	return true;
}

static void _destroy_platform(void) { platform_destroy(); }

static void _destroy_window(void) {
	if (_state->window) { platform_destroy_window(_state->window); }
	_state->window = NULL;
}

static void _framebuffer_callback(window_size new_size) {
	if (_state->config.platform_type == PLATFORM_TYPE_LINUX_WAYLAND) {
		if (_state->gpu.is_init) {
			_state->gpu.framebuffer_resize(&_state->gpu, new_size);
		}
	}
}

bool engine_init(engine_config config) {

	if (_state && (_state->init || _state->running)) { return false; }

	// Platform:
	if (!platform_init(config.platform_type)) {
		LOG_ERR("couldn't initialize platform");
		return false;
	}

	// Engine arenas:
	ASSERT(config.max_engine_memory_bytes == 2 * MEMORY_GIB);
	ASSERT(config.max_game_memory_bytes == MEMORY_GIB);
	if (!_create_state_and_arenas(&config)) {
		LOG_ERR("couldn't create arenas");
		return false;
	}
	_state->config = config;

	// Window:
	char win_title[256];
	snprintf(win_title, 256, STR_FMT " (%s)", STR_FMT_ARGS(config.window_title),
			 platform_type_name(config.platform_type));

	_state->window = platform_create_window(config.window_size, win_title);
	if (!_state->window) {
		LOG_ERR("couldn't create window");
		return false;
	}

	platform_register_framebuffer_size_callback(_framebuffer_callback);

	// Timing:
	{
		_state->timer.game_timestep_s = config.game_timestep_s;
		// _state.timer.render_target_frametime_s = config.target_frametime_s;
		_state->timer.current_time_s = platform_get_time_s();
		_state->timer.previous_time_s = _state->timer.current_time_s;
	}

	// Input:
	if (!engine_input_init()) { LOG_ERR("couldn't initialize input"); }

	// GPU:
	if (!_init_gpu()) {
		LOG_ERR("couldn't initialize gpu");
		return false;
	}

	gpu_image_extent game_resolution = {config.game_width, config.game_height};

	scratch_arena scratch;
	ASSERT(arena_get_scratch(NULL, &scratch));

	_state->renderer =
		renderer_init(_state->engine_arena, scratch.arena, _state->frame_arena,
					  &_state->gpu, game_resolution);
	if (!_state->renderer) {
		LOG_ERR("couldn't initialize renderer");
		return false;
	}

	arena_clear_scratch(scratch);

	// Game
	if (!_load_game()) {
		LOG_ERR("couldn't load game dll");
		return false;
	}

	_state->init = true;

	return true;
}

bool engine_run(void) {
	if (!_state->init || !_state->game_loaded) { return false; }

	// Some errors don't exit immediately, but we shouldn't return true in the
	// end.
	bool exit_status = true;

	game_api const game_funcs = _state->game_funcs;
	engine_api const engine_funcs = _state->engine_funcs;

	// Init game
	if (!game_funcs.game_init(&engine_funcs, _state->game_arena)) {
		return false;
	}

	_state->running = true;

	engine_timer* t = &_state->timer;
	bool _quit = false;

	while (!_quit && !game_funcs.game_should_quit()) {

		engine_timer_update(t);

		{ // Poll input
			platform_poll();
			if (platform_window_should_close(_state->window)) { break; }

			engine_input_state const* input_state = engine_input_update();

			if (input_state->released_keys[INPUT_KEY_R]) {
				LOG_WARN("reloading game...");
				game_state_ptr state = game_funcs.game_before_reload();
				if (!_unload_game_dll(_state->game_dll_handle)) {
					LOG_ERR("couldn't unload game dll");
					break;
				}
				if (!_load_game()) {
					LOG_ERR("couldn't reload game dll");
					break;
				}
				if (!game_funcs.game_reload(state)) {
					LOG_ERR("couldn't reload game");
					break;
				}
				LOG_WARN("game reloaded");
			}

			game_funcs.game_process_input(input_state);
		}

		// Step game many times at fixed rate
		while (t->frame_accumulator_s >= t->game_timestep_s) {
			if (!game_funcs.game_update(t->game_timestep_s)) {
				LOG_ERR("couldn't update game");
				exit_status = false;
				break;
			}

			t->frame_accumulator_s -= t->game_timestep_s;
		}

		if (exit_status == false) break;

		if (!renderer_begin_frame(_state->renderer)) {
			LOG_ERR("couldn't begin frame");
			break;
		}

		// Game draws only once per frame
		if (renderer_should_draw(_state->renderer)) {
			renderer_draw_item_array draw_items =
				renderer_draw_item_array_create(_state->frame_arena,
												RENDERER_MAX_DRAWS);
			if (!draw_items.raw) {
				LOG_ERR("couldn't allocate frame draw items array");
				break;
			}

			renderer_ui_item_array ui_items = renderer_ui_item_array_create(
				_state->frame_arena, RENDERER_MAX_UI_DRAWS);

			if (!ui_items.raw) {
				LOG_ERR("couldn't allocate frame ui items array");
				break;
			}
			renderer_packet packet = {0};
			packet.draw_items = draw_items;
			packet.ui_items = ui_items;

			game_funcs.game_draw(&packet);

			renderer_begin_pass(_state->renderer, packet.camera);

			if (!renderer_draw(_state->renderer, draw_items,
							   packet.draw_count)) {
				LOG_ERR("couldn't draw");
				break;
			}

			if (!renderer_draw_ui(_state->renderer, ui_items,
								  packet.ui_draw_count)) {
				LOG_ERR("couldn't draw ui");
				break;
			}

			renderer_end_pass(_state->renderer);
		}

		if (!renderer_end_frame(_state->renderer)) {
			LOG_ERR("couldn't end frame");
			break;
		}

		arena_reset(_state->frame_arena);

		/**
		 * [NOTE]: no sleep because vsync is on. don't know if I should rely on
		 * sleep or vsync yet.
		 */

		t->current_frame++;
	}

	_state->running = false;

	// Shutdown game
	if (!game_funcs.game_shutdown()) {
		LOG_ERR("couldn't shutdown game");
		return false;
	}

	return exit_status;
}

bool engine_shutdown(void) {
	if (!_state->init) { return true; }

	bool exit = true;
	if (_state->game_loaded) {
		if (!_unload_game_dll(_state->game_dll_handle)) {
			LOG_ERR("couldn't unload game");
			exit = false;
		}
		_state->game_dll_handle = NULL;
		_state->game_loaded = false;
	}
	_state->running = false;

	if (!renderer_shutdown(_state->renderer)) {
		LOG_ERR("couldn't destroy renderer");
		exit = false;
	}
	_state->gpu.wait_idle(&_state->gpu);
	_state->gpu.destroy(&_state->gpu);

	engine_input_shutdown();
	_destroy_window();

	if (!_destroy_state_and_arenas()) {
		LOG_ERR("couldn't destroy arenas");
		exit = false;
	}
	_state = NULL;
	// [NOTE]: _state doesn't exist anymore

	_destroy_platform();

	return exit;
}
