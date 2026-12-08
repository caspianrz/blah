#include "internal/blah_internal.h"
#include "internal/blah_platform.h"
#include "internal/blah_renderer.h"
#include "internal/hardware/blah_hardware_platform.h"

#include <blah_app.h>
#include <blah_scene_manager.h>
#include <blah_common.h>
#include <blah_time.h>
#include <blah_resource_monitor.h>

#include <algorithm>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <emscripten/html5.h>
#endif

using namespace Blah;

namespace {
	// Global App State
	Config	  app_config;
	std::unique_ptr<SceneManager> app_scenes;
	bool	  app_is_running	   = false;
	bool	  app_is_exiting	   = false;
	bool	  app_is_audio_running = false;
	u64		  app_time_last;
	u64		  app_time_accumulator = 0;
	u32		  app_flags			   = 0;
	TargetRef app_backbuffer;
	Renderer					 *app_renderer_api = nullptr;
	int							  foreground_limit = 0, background_limit = 0;
	u64							  last_render_start = 0;
	bool						  rendered			= false;
	bool						  pacing_enabled	= false;

	void get_drawable_size(int *w, int *h) {
		// Some renderer implementations might return their own size
		if (app_renderer_api->get_draw_size(w, h))
			return;

		// otherwise fallback to the platform size
		Platform::get_draw_size(w, h);
	}

	void set_audio_system(bool on) {
		if (on && !app_is_audio_running) {
			int more_on_emscripten = 1;
#ifdef __EMSCRIPTEN__
			more_on_emscripten = 4;
#endif
			app_is_audio_running = Internal::audio_init(
				app_config.audio_frequency_in_Hz, 1024 * more_on_emscripten);
		} else if (!on && app_is_audio_running) {
			Internal::audio_shutdown();
			app_is_audio_running = false;
		}
	}

	// A dummy Target that represents the Back Buffer.
	// It doesn't contain any data, rather it forwards calls along to the actual
	// BackBuffer.
	class BackBuffer final : public Target {
	  public:
		Attachments	 empty_textures;
		Attachments &textures() override {
			BLAH_ASSERT(false, "Backbuffer doesn't have any textures");
			return empty_textures;
		}
		const Attachments &textures() const override {
			BLAH_ASSERT(false, "Backbuffer doesn't have any textures");
			return empty_textures;
		}
		int width() const override {
			int w, h;
			get_drawable_size(&w, &h);
			return w;
		}
		int height() const override {
			int w, h;
			get_drawable_size(&w, &h);
			return h;
		}
		void clear(Color color, float depth, u8 stencil,
				   ClearMask mask) override {
			BLAH_ASSERT_RENDERER();
			if (app_renderer_api)
				app_renderer_api->clear_backbuffer(color, depth, stencil, mask);
		}
	};
} // namespace

bool App::run(const Config *c) {
	BLAH_ASSERT(!app_is_running, "The Application is already running");

	// copy config over
	if (!c)
		return false;
	app_config = *c;

	// exit the application by default
	if (!app_config.on_exit_request)
		app_config.on_exit_request = App::exit;

	// default renderer type
	if (app_config.renderer_type == RendererType::None)
		app_config.renderer_type = Renderer::default_type();

	// exit out if setup is wrong
	BLAH_ASSERT(c != nullptr, "The Application requires a valid Config");
	BLAH_ASSERT(c->name != nullptr, "The Application Name cannot be null");
	BLAH_ASSERT(c->width > 0 && c->height > 0,
				"The Width and Height must be larget than 0");
	BLAH_ASSERT(c->max_updates > 0, "Max Updates must be >= 1");
	BLAH_ASSERT(c->target_framerate > 0, "Target Framerate must be >= 1");

	if (app_is_running || c == nullptr || c->width <= 0 || c->height <= 0 ||
		c->max_updates <= 0 || c->target_framerate <= 0) {
		Internal::app_shutdown();
		return false;
	}

	// default values
	app_is_running = true;
	app_is_exiting = false;
	app_flags	   = app_config.flags;
	app_backbuffer = TargetRef(new BackBuffer());

	const auto initialize_renderer = [] {
		if (!Platform::init(app_config))
			return false;
		app_renderer_api =
			Renderer::try_make_renderer(app_config.renderer_type);
		return app_renderer_api && app_renderer_api->init();
	};
	if (!initialize_renderer()) {
		const auto fallback = Renderer::default_type();
		const bool retry	= app_config.renderer_fallback &&
							  app_config.renderer_type != fallback;
		Internal::app_shutdown();
		if (!retry) {
			Log::error("Failed to initialize the requested renderer");
			return false;
		}
		Log::warn(
			"Requested renderer failed; retrying with the platform default");
		Config config			 = *c;
		config.renderer_type	 = fallback;
		config.renderer_fallback = false;
		return App::run(&config);
	}
	if (get_flag(Flags::AudioEnabled))
		set_audio_system(true);

	auto &graphics = app_renderer_api->hardware;
	graphics.instancing = app_renderer_api->info.instancing;
	if (!graphics.max_texture_size && app_renderer_api->info.max_texture_size > 0)
		graphics.max_texture_size = static_cast<unsigned>(app_renderer_api->info.max_texture_size);
	HardwarePlatform::publish_renderer(std::move(graphics), app_renderer_api->hardware_adapter_key);

	// apply default flags
	Platform::set_app_flags(app_flags);
#ifndef __EMSCRIPTEN__
	if (!set_swap_interval(get_flag(Flags::VSync) ? 1 : 0)) {
		// SDL GPU swapchains are created in synchronized mode. OpenGL can
		// query the actual interval when the driver rejects the request.
		if (renderer().type != RendererType::OpenGL ||
			Platform::swap_interval())
			app_flags |= Flags::VSync;
		else
			app_flags &= ~Flags::VSync;
	}
#endif

	// input + poll the platform once
	Internal::input_init();
	Internal::input_step_state();
	Platform::update(Input::state);

	// startup
	if (app_config.on_startup != nullptr)
		app_config.on_startup();
	app_time_last		 = Platform::ticks();
	app_time_accumulator = 0;

	// display window
	Platform::ready();

	ResourceConfig resources;
	const auto volume_path = [](const char *path) {
		return path ? std::filesystem::u8path(path) : std::filesystem::path{};
	};
	resources.game_path = volume_path(App::path());
	resources.save_path = volume_path(App::user_path());
	ResourceMonitor::initialize(std::move(resources));
	ResourceMonitor::start();

	// Begin main loop
#ifdef __EMSCRIPTEN__
	emscripten_set_main_loop(Internal::app_step, 0, 1);
#else
	while (!app_is_exiting)
		Internal::app_step();
#endif

	// shutdown
	if (app_config.on_shutdown != nullptr)
		app_config.on_shutdown();
	Internal::app_shutdown();
	return true;
}

SceneManager &App::scenes() {
	if (!app_scenes)
		app_scenes = std::make_unique<SceneManager>();
	return *app_scenes;
}

bool App::is_running() {
	return app_is_running;
}

void Internal::app_step() {
	static const auto step = []() {
		Internal::input_step_state();
		Platform::update(Input::state);
		Internal::input_step_bindings();
		app_renderer_api->update();
		if (app_config.on_update != nullptr)
			app_config.on_update();
		if (app_config.automatic_scenes && app_scenes) {
			const Point size(App::backbuffer()->width(), App::backbuffer()->height());
			app_scenes->resize(size.x, size.y);
			app_scenes->poll_input();
			app_scenes->update(Time::delta);
		}
	};

	bool is_fixed_timestep = App::get_flag(Flags::FixedTimestep);
#if !defined(__EMSCRIPTEN__)
	const int  limit	 = App::focused() ? foreground_limit : background_limit;
	const u64  interval	 = limit > 0 ? Time::ticks_per_second / limit : 0;
	const u64  frame_due = rendered ? last_render_start + interval : 0;
	const bool paced	 = pacing_enabled;
#else
	constexpr int  limit	 = 0;
	constexpr bool paced	 = false;
	constexpr u64  frame_due = 0;
#endif

	bool simulation_behind = false;

	// Update in Fixed Timestep
	if (is_fixed_timestep) {
		u64 time_target = (u64) ((1.0 / app_config.target_framerate) *
								 Time::ticks_per_second);
		u64 ticks_curr	= Platform::ticks();
		u64 ticks_diff	= ticks_curr - app_time_last;
		app_time_last	= ticks_curr;
		app_time_accumulator += ticks_diff;

		// Browsers schedule frames; never block their event loop waiting for time.
#ifndef __EMSCRIPTEN__
		// do not let us run too fast
		while (app_time_accumulator < time_target) {
			// Wake for whichever comes first: the next simulation tick or
			// frame.
			if (paced && ticks_curr >= frame_due)
				break;
			auto wait = time_target - app_time_accumulator;
			if (paced)
				wait = std::min(wait, frame_due - ticks_curr);
			Platform::sleep_microseconds(wait);

			ticks_curr	  = Platform::ticks();
			ticks_diff	  = ticks_curr - app_time_last;
			app_time_last = ticks_curr;
			app_time_accumulator += ticks_diff;
		}

#endif

		// Paced presentation skips renders during catch-up instead of dropping
		// fixed simulation ticks. Legacy loops retain their bounded debt.
		u64 time_maximum = app_config.max_updates * time_target;
		if (!paced && app_time_accumulator > time_maximum)
			app_time_accumulator = time_maximum;

		// do as many updates as we can
		for (int update = 0; update < app_config.max_updates &&
							 app_time_accumulator >= time_target;
			 ++update) {
			app_time_accumulator -= time_target;

			Time::delta = (1.0f / app_config.target_framerate);

			if (Time::pause_timer > 0) {
				Time::pause_timer -= Time::delta;
				if (Time::pause_timer <= -0.0001)
					Time::delta = -Time::pause_timer;
				else
					continue;
			}

			Time::previous_ticks = Time::ticks;
			Time::ticks += time_target;
			Time::previous_seconds = Time::seconds;
			Time::seconds += Time::delta;

			step();
		}
		simulation_behind = app_time_accumulator >= time_target;
	}
	// Update with Variable Timestep
	else {
		auto ticks_curr = Platform::ticks();
#ifndef __EMSCRIPTEN__
		if (ticks_curr < frame_due) {
			Platform::sleep_microseconds(frame_due - ticks_curr);
			ticks_curr = Platform::ticks();
		}
#endif
		u64 ticks_diff = ticks_curr - app_time_last;
		app_time_last  = ticks_curr;
		app_time_accumulator += ticks_diff;

		Time::delta = ticks_diff / (float) Time::ticks_per_second;

		if (Time::pause_timer > 0) {
			Time::pause_timer -= Time::delta;
		} else {
			Time::previous_ticks = Time::ticks;
			Time::ticks += ticks_diff;
			Time::previous_seconds = Time::seconds;
			Time::seconds += Time::delta;

			step();
		}
	}

	// A fixed simulation tick can finish before the next presentation is due.
	const auto render_start = Platform::ticks();
	if (!app_is_exiting && !simulation_behind && render_start >= frame_due) {
		last_render_start = render_start;
		rendered		  = true;
		Internal::begin_render_stats();
		app_renderer_api->before_render();
		if (app_config.on_render != nullptr)
			app_config.on_render();
		if (app_config.automatic_scenes && app_scenes) {
			app_scenes->resize(app_backbuffer->width(),
							   app_backbuffer->height());
			app_scenes->render();
		}
		const auto cpu_render_ms = (Platform::ticks() - render_start) * .001;
		app_renderer_api->after_render();
		Internal::end_render_stats(cpu_render_ms);
#if defined(BLAH_TEXTURE_ATLASES) && defined(BLAH_NO_SHARED_PTR)
		Internal::trim_sprite_textures();
#endif
		Platform::present();
		const auto frame_budget =
			paced && limit > 0 ? limit
							   : (!paced && is_fixed_timestep
									  ? app_config.target_framerate
									  : app_config.resource_frame_budget_fps);
		ResourceMonitor::update(frame_budget);
	}

	// Update audio
	if (app_is_audio_running)
		Blah::Internal::audio_update();

#ifdef __EMSCRIPTEN__
	// App::run cannot resume after emscripten_set_main_loop, so finish here.
	if (app_is_exiting) {
		emscripten_cancel_main_loop();
		if (app_config.on_shutdown != nullptr)
			app_config.on_shutdown();
		Internal::app_shutdown();
	}
#endif
}

void Internal::app_shutdown() {
	if (app_scenes) {
		app_scenes->shutdown();
		app_scenes.reset();
	}
	ResourceMonitor::shutdown();
	// shutdown systems
#ifdef BLAH_TEXTURE_ATLASES
	Internal::reset_sprite_assets();
#endif
	Internal::input_shutdown();
	if (app_renderer_api) {
		HardwarePlatform::publish_renderer({});
		app_renderer_api->shutdown();
		delete app_renderer_api;
		app_renderer_api = nullptr;
	}
	set_audio_system(false);
	Platform::shutdown();

	// clear static App state
	app_config			 = Config();
	app_is_running		 = false;
	app_is_exiting		 = false;
	app_time_last		 = 0;
	app_time_accumulator = 0;
	app_backbuffer		 = TargetRef();
	foreground_limit = background_limit = 0;
	pacing_enabled						= false;
	last_render_start					= 0;
	rendered							= false;

	// clear static Time state
	Time::ticks			   = 0;
	Time::seconds		   = 0;
	Time::previous_ticks   = 0;
	Time::previous_seconds = 0;
	Time::delta			   = 0;
}

Renderer *Internal::app_renderer() {
	return app_renderer_api;
}

void App::exit() {
	BLAH_ASSERT_RUNNING();
	if (!app_is_exiting && app_is_running)
		app_is_exiting = true;
}

const Config &App::config() {
	BLAH_ASSERT_RUNNING();
	return app_config;
}

const char *App::path() {
	BLAH_ASSERT_RUNNING();
	return Platform::app_path();
}

const char *App::user_path() {
	BLAH_ASSERT_RUNNING();
	return Platform::user_path();
}

const char *App::get_title() {
	BLAH_ASSERT_RUNNING();
	return Platform::get_title();
}

void App::set_title(const char *title) {
	BLAH_ASSERT_RUNNING();
	Platform::set_title(title);
}

Point App::get_position() {
	BLAH_ASSERT_RUNNING();
	Point result;
	Platform::get_position(&result.x, &result.y);
	return result;
}

void App::set_position(Point point) {
	BLAH_ASSERT_RUNNING();
	Platform::set_position(point.x, point.y);
}

Point App::get_size() {
	BLAH_ASSERT_RUNNING();
	Point result;
	Platform::get_size(&result.x, &result.y);
	return result;
}

void App::set_size(Point point) {
	BLAH_ASSERT_RUNNING();
	Platform::set_size(point.x, point.y);
}

bool App::focused() {
	BLAH_ASSERT_RUNNING();
	return Platform::get_focused();
}

void App::set_flag(u32 flag, bool enabled) {
	BLAH_ASSERT_RUNNING();

#ifndef __EMSCRIPTEN__
	if ((flag & Flags::VSync) && app_renderer_api) {
		if (!set_swap_interval(enabled ? 1 : 0))
			Log::warn(
				"The active renderer rejected the requested swap interval");
		flag &= ~Flags::VSync;
	}
#endif
	const u32 was = app_flags;

	if (enabled)
		app_flags |= flag;
	else
		app_flags &= ~flag;

	if (was != app_flags) {
		Platform::set_app_flags(app_flags);

		// potentially toggle audio system
		set_audio_system(get_flag(Flags::AudioEnabled));
	}
}

bool App::get_flag(u32 flag) {
	BLAH_ASSERT_RUNNING();
	return ((app_flags & flag) == flag);
}

const RendererInfo &App::renderer() {
	BLAH_ASSERT_RUNNING();
	BLAH_ASSERT_RENDERER();
	return app_renderer_api->info;
}

const TargetRef &App::backbuffer() {
	BLAH_ASSERT_RUNNING();
	return app_backbuffer;
}

std::string App::preference_path(const char *application) {
	return Platform::preference_path(application);
}

const char *App::renderer_name(RendererType type) {
	switch (type) {
		case RendererType::OpenGL:
			return "OpenGL";
		case RendererType::D3D11:
			return "Direct3D 11";
		case RendererType::D3D12:
			return "Direct3D 12";
		case RendererType::Vulkan:
			return "Vulkan";
		case RendererType::Metal:
			return "Metal";
		default:
			return "Automatic";
	}
}

std::vector<RendererType> App::available_renderers() {
	std::vector<RendererType> result;
	for (auto type:
		 {RendererType::OpenGL, RendererType::D3D11, RendererType::D3D12,
		  RendererType::Vulkan, RendererType::Metal}) {
		std::unique_ptr<Renderer> renderer(Renderer::try_make_renderer(type));
		if (renderer &&
			((app_renderer_api && type == app_renderer_api->info.type) ||
			 Platform::renderer_supported(type)))
			result.push_back(type);
	}
	return result;
}

std::vector<DisplayInfo> App::displays() {
	return Platform::displays();
}
bool App::can_move_between_displays() {
	return Platform::can_move_between_displays();
}
WindowState App::window_state() {
	return Platform::window_state();
}

bool App::set_window_state(const WindowState &state, bool restore_position) {
	const bool success = Platform::set_window_state(state, restore_position);
	if (window_state().mode == WindowMode::Windowed)
		app_flags &= ~Flags::Fullscreen;
	else
		app_flags |= Flags::Fullscreen;
	return success;
}

bool App::supports_swap_interval(int interval) {
	return app_renderer_api && (interval == 0 || interval == 1) &&
		   app_renderer_api->supports_swap_interval(interval);
}

bool App::set_swap_interval(int interval) {
	if (interval != 0 && interval != 1)
		return false;
	const auto type = renderer().type;
	if (type == RendererType::OpenGL
			? !Platform::set_swap_interval(interval)
			: !app_renderer_api->set_swap_interval(interval))
		return false;
	if (interval)
		app_flags |= Flags::VSync;
	else
		app_flags &= ~Flags::VSync;
	return true;
}

void App::set_frame_limits(int foreground, int background) {
	pacing_enabled	 = true;
	foreground_limit = std::clamp(foreground, 0, 1000);
	background_limit = std::clamp(background, 0, 1000);
}

void System::open_url(const char *url) {
	BLAH_ASSERT_RUNNING();
	Platform::open_url(url);
}
