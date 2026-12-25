#include <core/log.h>
#include <engine/engine_api.h>
#include <engine/game_api.h>
#include <math.h>
#include <strings/string.h>

#include <stdbool.h>

string game_get_version(void) { return str("0.0.1"); }

static gpu_color const player_color = {.floats = {.8f, 0.f, .9f, 1.f}};
static gpu_color const BLUE = {.floats = {0.f, 0.f, 1.f, 1.f}};
static gpu_color const RED = {.floats = {1.f, 0.f, 0.f, 1.f}};
static UNUSED gpu_color const GREEN = {.floats = {0.f, 1.f, 0.f, 1.f}};

static vec2 const size_small = {{16, 16}};
static vec2 const size_medium = {{32, 32}};
static vec2 const size_big = {{64, 64}};
static vec2 const player_sizes[] = {size_small, size_medium, size_big};

typedef enum direction {
	UP,
	DOWN,
	LEFT,
	RIGHT,
} direction;

typedef struct game_state {
	arena_t* game_arena;

	engine_api const* engine_ptr;
	uint64_t ticks;
	uint64_t frames;

	vec2 player_pos;
	uint32_t player_size_idx;
	texture_handle player_texture;
	direction player_dir;
	vec2 player_velocity;

	camera_2d_handle camera_center;
	camera_2d_handle camera_player;
	bool focus_center;
} game_state;

static game_state* _state = NULL;

static bool game_init(engine_api const* engine_api, arena_t* game_arena) {
	LOG_DEBUG("initializing game..");
	UNUSED string engine_version = engine_api->get_version();
	LOG_DEBUG("game intialized with engine API version " STR_FMT,
			  STR_FMT_ARGS(engine_version));

	_state = arena_push_z(game_arena, game_state);
	if (!_state) {
		LOG_ERR("couldn't allocate game state");
		return false;
	}

	camera_2d_props cam_props = {0};
	{
		cam_props.dimensions = (gpu_image_extent){320, 180};
		cam_props.zoom = 1.f;
	}
	_state->camera_center = engine_api->camera_get_default();

	cam_props.position = (vec2){.x = 157.f, .y = 87.f};
	_state->camera_player = engine_api->camera_create(cam_props);
	_state->player_texture =
		engine_api->texture_create(str("player_atlas.qoi"));
	ensure_handle(_state->player_texture.handle);

	_state->focus_center = false;
	_state->game_arena = game_arena;
	_state->engine_ptr = engine_api;
	_state->player_size_idx = 0;
	return true;
}

static void game_process_input(engine_input_state const* input) {
	float speed = 2.f;
	_state->player_velocity = (vec2){{0}};
	if (input->pressed_keys[INPUT_KEY_W]) {
		_state->player_velocity.y -= speed;
		_state->player_dir = UP;
	}
	if (input->pressed_keys[INPUT_KEY_A]) {
		_state->player_velocity.x -= speed;
		_state->player_dir = LEFT;
	}
	if (input->pressed_keys[INPUT_KEY_S]) {
		_state->player_velocity.y += speed;
		_state->player_dir = DOWN;
	}
	if (input->pressed_keys[INPUT_KEY_D]) {
		_state->player_velocity.x += speed;
		_state->player_dir = RIGHT;
	}
	if (input->released_keys[INPUT_KEY_SPACE]) {
		_state->player_size_idx =
			(_state->player_size_idx + 1) % countof(player_sizes);
	}
	if (input->released_keys[INPUT_KEY_C]) {
		_state->focus_center = !_state->focus_center;
	}
}

static bool game_update(double delta) {
	UNUSED static double elapsed = 0.f;
	elapsed += delta;
	_state->ticks++;

	_state->player_pos = vec2_add(_state->player_pos, _state->player_velocity);
	uint32_t player_sprite_idx = 0;
	switch (_state->player_dir) {
	case UP: player_sprite_idx = 0; break;
	case DOWN: player_sprite_idx = 0; break;
	case LEFT: player_sprite_idx = 2; break;
	case RIGHT: player_sprite_idx = 1; break;
	};
	_state->engine_ptr->texture_set_sprite(_state->player_texture,
										   player_sprite_idx);
	return true;
}

static bool game_should_quit(void) { return _state->ticks > 100000; }

static void game_draw(renderer_packet* out) {

	if (_state->focus_center) {
		out->camera = _state->camera_center;
	} else {
		out->camera = _state->camera_player;
		camera_2d_props props =
			_state->engine_ptr->camera_get(_state->camera_player);
		props.position = _state->player_pos;
		_state->engine_ptr->camera_update(_state->camera_player, props);
	}

	uint64_t i = 0;
	// for (i = 0; i < MAX_DRAW_ITEMS; i++) {
	renderer_draw_item* player_draw = NULL;
	if (!renderer_draw_item_array_at(out->draw_items, &player_draw, i)) {
		LOG_ERR("can't index draw items array");
		return;
	}
	ASSERT(player_draw);

	player_draw->texture = _state->player_texture;
	player_draw->color = player_color;
	player_draw->position = _state->player_pos;
	player_draw->scale = player_sizes[_state->player_size_idx];
	out->draw_count++;
	// }

	// corners
	static vec2 const corners[4] = {
		{.x = -160.f, .y = -90.f},
		{.x = -160.f, .y = 90.f},
		{.x = 160.f, .y = -90.f},
		{.x = 160.f, .y = 90.f},
	};
	for (i = 1; i < 5; i++) {
		renderer_draw_item* draw = NULL;
		ASSERT(renderer_draw_item_array_at(out->draw_items, &draw, i));
		draw->color = player_color;
		draw->position = corners[i - 1];
		draw->scale = (vec2){{4.f, 4.f}};
		out->draw_count++;
	}

	// x axis
	for (int32_t x = -158; x <= 158; x += 2) {
		renderer_draw_item* draw = NULL;
		ASSERT(renderer_draw_item_array_at(out->draw_items, &draw, i++));
		draw->color = BLUE;
		draw->position = (vec2){.x = x, .y = 0.f};
		draw->scale = (vec2){{1.f, 1.f}};
		out->draw_count++;
	}

	// y axis
	for (int32_t y = -88; y <= 88; y += 2) {
		renderer_draw_item* draw = NULL;
		ASSERT(renderer_draw_item_array_at(out->draw_items, &draw, i++));
		draw->color = RED;
		draw->position = (vec2){.x = 0, .y = y};
		draw->scale = (vec2){{1.f, 1.f}};
		out->draw_count++;
	}

	string msg = str("Hello from game\nNew line :)");
	renderer_ui_item* ui = NULL;
	ASSERT(renderer_ui_item_array_at(out->ui_items, &ui, 0));
	{
		ui->position = (vec2){{.1f, .1f}};
		ui->size = (vec2){{0, 12}};
		ui->space = RENDERER_SPACE_UV;
		ui->msg = msg;
	}
	ASSERT(renderer_ui_item_array_at(out->ui_items, &ui, 1));
	{
		ui->position = (vec2){{15.f, 15.f}};
		ui->size = (vec2){{0, 4}};
		ui->space = RENDERER_SPACE_WORLD;
		ui->msg = str("world space");
	}
	out->ui_draw_count = 2;

	_state->frames++;
}

game_state_ptr game_before_reload(void) { return _state; }

bool game_reload(game_state_ptr state) {
	_state = state;
	LOG_INFO("reloaded game from state %p at tick %ld (frame %ld)", state,
			 _state->frames, _state->ticks);
	return true;
}

static bool game_shutdown(void) {
	LOG_INFO("shutting down game");
	_state->engine_ptr->texture_destroy(_state->player_texture);
	return true;
}

void game_get_functions(game_api* out) {
	*out = (game_api){0};
	out->game_get_version = game_get_version;
	out->game_init = game_init;
	out->game_process_input = game_process_input;
	out->game_should_quit = game_should_quit;
	out->game_update = game_update;
	out->game_draw = game_draw;
	out->game_before_reload = game_before_reload;
	out->game_reload = game_reload;
	out->game_shutdown = game_shutdown;
}
