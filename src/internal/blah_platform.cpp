#include "blah_platform.h"

#include <blah_app.h>
#include <blah_common.h>
#include <blah_filesystem.h>
#include <blah_input.h>
#include <blah_time.h>

#include <SDL3/SDL.h>

// for File Reading / Writing
#include <algorithm>
#include <cstring>
#include <filesystem>

// Windows requires a few extra includes
#if _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h> // for ShellExecute for dir_explore
#endif

// Macro defined by X11 conflicts with MouseButton enum
#undef None

namespace Blah {
	void blah_sdl_log(void *userdata, int category, SDL_LogPriority priority,
					  const char *message) {
		if (priority <= SDL_LOG_PRIORITY_INFO)
			Log::info(message);
		else if (priority <= SDL_LOG_PRIORITY_WARN)
			Log::warn(message);
		else
			Log::error(message);
	}

	int blah_sdl_find_joystick_index(SDL_Joystick **joysticks,
									 SDL_JoystickID instance_id) {
		for (int i = 0; i < Input::max_controllers; i++)
			if (joysticks[i] != nullptr &&
				SDL_GetJoystickID(joysticks[i]) == instance_id)
				return i;
		return -1;
	}

	int blah_sdl_find_gamepad_index(SDL_Gamepad	 **gamepads,
									SDL_JoystickID instance_id) {
		for (int i = 0; i < Input::max_controllers; i++) {
			if (gamepads[i] != nullptr) {
				auto joystick = SDL_GetGamepadJoystick(gamepads[i]);
				if (SDL_GetJoystickID(joystick) == instance_id)
					return i;
			}
		}
		return -1;
	}

	struct SDL3_File : public File {
		SDL_IOStream *handle;

		SDL3_File(SDL_IOStream *handle) : handle(handle) {
		}

		~SDL3_File() {
			if (handle)
				SDL_CloseIO(handle);
		}

		size_t length() override {
			return static_cast<size_t>(SDL_GetIOSize(handle));
		}

		size_t position() override {
			return static_cast<size_t>(SDL_TellIO(handle));
		}

		size_t seek(size_t position) override {
			return static_cast<size_t>(SDL_SeekIO(
				handle, static_cast<Sint64>(position), SDL_IO_SEEK_SET));
		}

		size_t read(void *buffer, size_t length) override {
			return SDL_ReadIO(handle, buffer, length);
		}

		size_t write(const void *buffer, size_t length) override {
			return SDL_WriteIO(handle, buffer, length);
		}
	};

	SDL_Window	 *sdl3_window = nullptr;
	SDL_Joystick *sdl3_joysticks[Input::max_controllers];
	SDL_Gamepad	 *sdl3_gamepads[Input::max_controllers];

	const char *sdl3_base_path_value = nullptr;
	char *sdl3_user_path_value = nullptr;
	char *sdl3_clipboard_text  = nullptr;

	bool sdl3_displayed = false;
} // namespace Blah

using namespace Blah;

namespace {
	void configure_gl_attributes() {
#ifdef __EMSCRIPTEN__
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,
							SDL_GL_CONTEXT_PROFILE_ES);
#else
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,
							SDL_GL_CONTEXT_PROFILE_CORE);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS,
							SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
		SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

		// TODO:
		// This should be controlled via the gfx api somehow?
		SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
		SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 4);
#endif
	}
} // namespace

bool Platform::init(const Config &config) {
	// TODO:
	// control this via some kind of config flag
#ifndef __EMSCRIPTEN__
	// Note: Emscripten gets a Stack Overflow if this is assigned to Verbose,
	// even when increasing the node stack size to +8mb. Some kind of SDL2
	// problem?
	SDL_SetLogPriorities(SDL_LOG_PRIORITY_VERBOSE);
#endif
	SDL_SetLogOutputFunction(blah_sdl_log, nullptr);

	// Get SDL version
	int version = SDL_GetVersion();

	Log::info("SDL v%i.%i.%i", SDL_VERSIONNUM_MAJOR(version),
			  SDL_VERSIONNUM_MINOR(version), SDL_VERSIONNUM_MICRO(version));

	// Make us DPI aware on Windows
	// SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
	// SDL_SetHint(SDL_HINT_WINDOWS_DPI_SCALING, "1");

	// initialize SDL
	if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
		Log::error("Failed to initialize SDL3: %s", SDL_GetError());
		return false;
	}

	int flags = SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN;

	// enable OpenGL
	if (config.renderer_type == RendererType::OpenGL) {
		flags |= SDL_WINDOW_OPENGL;

		configure_gl_attributes();
	}

	// create the window
	sdl3_window =
		SDL_CreateWindow(config.name, config.width, config.height, flags);

	if (sdl3_window == nullptr) {
		Log::error("Failed to create a Window");
		return false;
	} else {
		SDL_SetWindowPosition(sdl3_window, SDL_WINDOWPOS_CENTERED,
							  SDL_WINDOWPOS_CENTERED);
	}

	for (int i = 0; i < Input::max_controllers; i++) {
		sdl3_joysticks[i] = nullptr;
		sdl3_gamepads[i]  = nullptr;
	}

	return true;
}

void Platform::ready() {
}

void Platform::shutdown() {
	if (sdl3_window != nullptr)
		SDL_DestroyWindow(sdl3_window);
	sdl3_window	   = nullptr;
	sdl3_displayed = false;

	// SDL owns the cached base path and frees it in SDL_Quit.
	sdl3_base_path_value = nullptr;

	if (sdl3_user_path_value != nullptr)
		SDL_free(sdl3_user_path_value);
	sdl3_user_path_value = nullptr;

	if (sdl3_clipboard_text != nullptr)
		SDL_free(sdl3_clipboard_text);
	sdl3_clipboard_text = nullptr;

	SDL_Quit();
}

u64 Platform::ticks() {
	auto counter	= SDL_GetPerformanceCounter();
	auto per_second = (double) SDL_GetPerformanceFrequency();
	return (u64) (counter * (Time::ticks_per_second / per_second));
}

void Platform::update(InputState &state) {
	// update the mouse every frame
	{
		float x, y;
#ifdef __EMSCRIPTEN__
		// Browsers expose canvas-relative coordinates, not desktop positions.
		SDL_GetMouseState(&x, &y);
		state.mouse.on_move(Vec2f(x, y), Vec2f(x, y));
#else
		int win_x, win_y;

		SDL_GetWindowPosition(sdl3_window, &win_x, &win_y);
		SDL_GetGlobalMouseState(&x, &y);

		state.mouse.on_move(Vec2f((float) (x - win_x), (float) (y - win_y)),
							Vec2f((float) x, (float) y));
#endif
	}

	// poll normal events
	SDL_Event event;
	while (SDL_PollEvent(&event)) {
		if (event.type == SDL_EVENT_QUIT) {
			auto &config = App::config();
			if (config.on_exit_request != nullptr)
				config.on_exit_request();
		}
		// Mouse
		else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
			MouseButton btn = MouseButton::None;
			if (event.button.button == SDL_BUTTON_LEFT)
				btn = MouseButton::Left;
			else if (event.button.button == SDL_BUTTON_RIGHT)
				btn = MouseButton::Right;
			else if (event.button.button == SDL_BUTTON_MIDDLE)
				btn = MouseButton::Middle;

			state.mouse.on_press(btn);
			state.mouse_emulated_by_touch |= event.button.which == SDL_TOUCH_MOUSEID;
		} else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
			MouseButton btn = MouseButton::None;
			if (event.button.button == SDL_BUTTON_LEFT)
				btn = MouseButton::Left;
			else if (event.button.button == SDL_BUTTON_RIGHT)
				btn = MouseButton::Right;
			else if (event.button.button == SDL_BUTTON_MIDDLE)
				btn = MouseButton::Middle;

			state.mouse.on_release(btn);
			state.mouse_emulated_by_touch |= event.button.which == SDL_TOUCH_MOUSEID;
		} else if (event.type == SDL_EVENT_MOUSE_MOTION) {
			state.mouse_emulated_by_touch |= event.motion.which == SDL_TOUCH_MOUSEID;
		} else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
			state.mouse.wheel = Point(event.wheel.x, event.wheel.y);
		}
		// Keyboard
		else if (event.type == SDL_EVENT_KEY_DOWN) {
			if (!event.key.repeat)
				state.keyboard.on_press((Key) event.key.scancode);
		} else if (event.type == SDL_EVENT_KEY_UP) {
			if (!event.key.repeat)
				state.keyboard.on_release((Key) event.key.scancode);
		} else if (event.type == SDL_EVENT_TEXT_INPUT) {
			state.keyboard.text += event.text.text;
			state.keyboard.composition.text.clear();
			state.keyboard.composition.changed = true;
		} else if (event.type == SDL_EVENT_TEXT_EDITING) {
			auto &composition = state.keyboard.composition;
			composition.text = event.edit.text;
			composition.start = event.edit.start;
			composition.length = event.edit.length;
			composition.changed = true;
		} else if (event.type == SDL_EVENT_FINGER_DOWN || event.type == SDL_EVENT_FINGER_UP ||
			event.type == SDL_EVENT_FINGER_MOTION || event.type == SDL_EVENT_FINGER_CANCELED) {
			const auto &finger = event.tfinger;
			if (finger.touchID != SDL_MOUSE_TOUCHID) {
				auto type = TouchEvent::Type::move;
				if (event.type == SDL_EVENT_FINGER_DOWN)
					type = TouchEvent::Type::press;
				else if (event.type == SDL_EVENT_FINGER_UP)
					type = TouchEvent::Type::release;
				else if (event.type == SDL_EVENT_FINGER_CANCELED)
					type = TouchEvent::Type::cancel;
				state.touch_events.push_back({type, static_cast<i64>(finger.touchID),
					static_cast<i64>(finger.fingerID), {finger.x, finger.y}});
			}
		}
		// Joystick Controller
		else if (event.type == SDL_EVENT_JOYSTICK_ADDED) {
			auto index = event.jdevice.which;

			if (SDL_IsGamepad(index) == false && index >= 0 &&
				index < Input::max_controllers) {
				auto ptr = sdl3_joysticks[index] = SDL_OpenJoystick(index);
				auto name						 = SDL_GetJoystickName(ptr);
				auto button_count = SDL_GetNumJoystickButtons(ptr);
				auto axis_count	  = SDL_GetNumJoystickAxes(ptr);
				auto vendor		  = SDL_GetJoystickVendor(ptr);
				auto product	  = SDL_GetJoystickProduct(ptr);
				auto version	  = SDL_GetJoystickProductVersion(ptr);

				state.controllers[index].on_connect(name, 0, button_count,
													axis_count, vendor, product,
													version);
			}
		} else if (event.type == SDL_EVENT_JOYSTICK_REMOVED) {
			auto index = blah_sdl_find_joystick_index(sdl3_joysticks,
													  event.jdevice.which);
			if (index >= 0) {
				if (SDL_IsGamepad(index) == false) {
					state.controllers[index].on_disconnect();
					SDL_CloseJoystick(sdl3_joysticks[index]);
				}
			}
		} else if (event.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN) {
			auto index = blah_sdl_find_joystick_index(sdl3_joysticks,
													  event.jdevice.which);
			if (index >= 0) {
				if (SDL_IsGamepad(index) == false)
					state.controllers[index].on_press(
						(Button) event.jbutton.button);
			}
		} else if (event.type == SDL_EVENT_JOYSTICK_BUTTON_UP) {
			auto index = blah_sdl_find_joystick_index(sdl3_joysticks,
													  event.jdevice.which);
			if (index >= 0) {
				if (SDL_IsGamepad(index) == false)
					state.controllers[index].on_release(
						(Button) event.jbutton.button);
			}
		} else if (event.type == SDL_EVENT_JOYSTICK_AXIS_MOTION) {
			auto index = blah_sdl_find_joystick_index(sdl3_joysticks,
													  event.jdevice.which);
			if (index >= 0) {
				if (SDL_IsGamepad(index) == false) {
					float value;
					if (event.jaxis.value >= 0)
						value = event.jaxis.value / 32767.0f;
					else
						value = event.jaxis.value / 32768.0f;
					state.controllers[index].on_axis((Axis) event.jaxis.axis,
													 value);
				}
			}
		}
		// Gamepad Controller
		else if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
			auto index = event.cdevice.which;
			if (index >= 0 && index < Input::max_controllers) {
				auto ptr = sdl3_gamepads[index] = SDL_OpenGamepad(index);
				auto name						= SDL_GetGamepadName(ptr);
				auto vendor						= SDL_GetGamepadVendor(ptr);
				auto product					= SDL_GetGamepadProduct(ptr);
				auto version = SDL_GetGamepadProductVersion(ptr);

				state.controllers[index].on_connect(name, 1, 15, 6, vendor,
													product, version);
			}
		} else if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
			auto index =
				blah_sdl_find_gamepad_index(sdl3_gamepads, event.cdevice.which);
			if (index >= 0) {
				state.controllers[index].on_disconnect();
				SDL_CloseGamepad(sdl3_gamepads[index]);
			}
		} else if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
			auto index =
				blah_sdl_find_gamepad_index(sdl3_gamepads, event.gbutton.which);

			if (index >= 0) {
				Button button = Button::None;

				if (event.gbutton.button < 15)
					button = (Button) event.gbutton.button;

				// NOTE: These map directly to Engine Buttons enum!
				state.controllers[index].on_press(button);
			}
		} else if (event.type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
			auto index =
				blah_sdl_find_gamepad_index(sdl3_gamepads, event.gbutton.which);

			if (index >= 0) {
				Button button = Button::None;

				if (event.gbutton.button < 15)
					button = (Button) event.gbutton.button;

				// NOTE: These map directly to Engine Buttons enum!
				state.controllers[index].on_release(button);
			}
		} else if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
			auto index =
				blah_sdl_find_gamepad_index(sdl3_gamepads, event.gaxis.which);

			if (index >= 0) {
				Axis axis = Axis::None;

				if (event.gaxis.axis < 6)
					axis = (Axis) event.gaxis.axis;

				float value;

				if (event.gaxis.value >= 0)
					value = event.gaxis.value / 32767.0f;
				else
					value = event.gaxis.value / 32768.0f;

				state.controllers[index].on_axis(axis, value);
			}
		}
	}
}

void Platform::sleep(int milliseconds) {
	if (milliseconds >= 0)
		SDL_Delay((u32) milliseconds);
}

void Platform::present() {
	if (App::renderer().type == RendererType::OpenGL)
		SDL_GL_SwapWindow(sdl3_window);

	// display the window
	// this avoids a short black screen on macOS
	if (!sdl3_displayed) {
		SDL_ShowWindow(sdl3_window);
		sdl3_displayed = true;
	}
}

void Platform::set_app_flags(u32 flags) {
	// Toggle Fullscreen
	if (bool(SDL_GetWindowFlags(sdl3_window) & SDL_WINDOW_FULLSCREEN) !=
		bool(flags & Flags::Fullscreen))
		SDL_SetWindowFullscreen(sdl3_window, (flags & Flags::Fullscreen) != 0);

	// Toggle Resizable
	SDL_SetWindowResizable(sdl3_window,
						   ((flags & Flags::Resizable) != 0) ? true : false);

}

const char *Platform::get_title() {
	return SDL_GetWindowTitle(sdl3_window);
}

void Platform::set_title(const char *title) {
	SDL_SetWindowTitle(sdl3_window, title);
}

void Platform::get_position(int *x, int *y) {
	SDL_GetWindowPosition(sdl3_window, x, y);
}

void Platform::set_position(int x, int y) {
	SDL_SetWindowPosition(sdl3_window, x, y);
}

bool Platform::get_focused() {
	auto flags = SDL_GetWindowFlags(sdl3_window);
	return (flags & SDL_WINDOW_INPUT_FOCUS) != 0 &&
		   (flags & SDL_WINDOW_MINIMIZED) == 0;
}

void Platform::get_size(int *width, int *height) {
	SDL_GetWindowSize(sdl3_window, width, height);
}

void Platform::set_size(int width, int height) {
	SDL_SetWindowSize(sdl3_window, width, height);
}

void Platform::get_draw_size(int *width, int *height) {
	SDL_GetWindowSizeInPixels(sdl3_window, width, height);
}

const char *Platform::app_path() {
	if (sdl3_base_path_value == nullptr)
		sdl3_base_path_value = SDL_GetBasePath();
	return sdl3_base_path_value;
}

const char *Platform::user_path() {
	if (sdl3_user_path_value == nullptr) {
		auto &config		 = App::config();
		sdl3_user_path_value = SDL_GetPrefPath(nullptr, config.name);
	}

	return sdl3_user_path_value;
}

FileRef Platform::file_open(const char *path, FileMode mode) {
	const char *sdl_mode = "";

	switch (mode) {
		case FileMode::OpenRead:
			sdl_mode = "rb";
			break;
		case FileMode::Open:
			sdl_mode = "r+b";
			break;
		case FileMode::CreateWrite:
			sdl_mode = "wb";
			break;
		case FileMode::Create:
			sdl_mode = "w+b";
			break;
	}

	auto ptr = SDL_IOFromFile(path, sdl_mode);
	if (!ptr)
		return FileRef();

	return FileRef(new SDL3_File(ptr));
}

bool Platform::file_exists(const char *path) {
	return std::filesystem::is_regular_file(path);
}

bool Platform::file_delete(const char *path) {
	return std::filesystem::remove(path);
}

bool Platform::dir_create(const char *path) {
	return std::filesystem::create_directories(path);
}

bool Platform::dir_exists(const char *path) {
	return std::filesystem::is_directory(path);
}

bool Platform::dir_delete(const char *path) {
	return std::filesystem::remove_all(path) > 0;
}

void Platform::dir_enumerate(Vector<FilePath> &list, const char *path,
							 bool recursive) {
	if (std::filesystem::is_directory(path)) {
		if (recursive) {
			for (auto &p: std::filesystem::recursive_directory_iterator(path))
				list.emplace_back(p.path().string().c_str());
		} else {
			for (auto &p: std::filesystem::directory_iterator(path))
				list.emplace_back(p.path().string().c_str());
		}
	}
}

void Platform::dir_explore(const char *path) {
#if _WIN32

	ShellExecute(NULL, "open", path, NULL, NULL, SW_SHOWDEFAULT);

#elif __linux__

	system(String::fmt("xdg-open \"%s\"", path).cstr());

#else

	system(String::fmt("open \"%s\"", path).cstr());

#endif
}

void Platform::set_text_input(bool enabled) {
	if (!sdl3_window) return;
	if (enabled) SDL_StartTextInput(sdl3_window);
	else SDL_StopTextInput(sdl3_window);
}

void Platform::set_clipboard(const char *text) {
	SDL_SetClipboardText(text);
}

const char *Platform::get_clipboard() {
	// free previous clipboard text
	if (sdl3_clipboard_text != nullptr)
		SDL_free(sdl3_clipboard_text);

	sdl3_clipboard_text = SDL_GetClipboardText();
	return sdl3_clipboard_text;
}

void *Platform::gl_get_func(const char *name) {
	return (void *) SDL_GL_GetProcAddress(name);
}

void *Platform::gl_context_create() {
	void *pointer = SDL_GL_CreateContext(sdl3_window);
	if (pointer == nullptr)
		Log::error("SDL_GL_CreateContext failed: %s", SDL_GetError());
	return pointer;
}

void Platform::gl_context_make_current(void *context) {
	SDL_GL_MakeCurrent(sdl3_window, (SDL_GLContext) context);
}

void Platform::gl_context_destroy(void *context) {
	SDL_GL_DestroyContext((SDL_GLContext) context);
}

void *Platform::sdl_window() {
	return sdl3_window;
}

void *Platform::win32_get_hwnd() {
#if _WIN32
	return SDL_GetPointerProperty(SDL_GetWindowProperties(sdl3_window),
								  SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
#else
	return nullptr;
#endif
}

void Platform::open_url(const char *url) {
	SDL_OpenURL(url);
}

std::string Platform::preference_path(const char *application) {
	auto	   *path   = SDL_GetPrefPath(nullptr, application);
	std::string result = path ? path : "";
	SDL_free(path);
	return result;
}

void Platform::sleep_microseconds(u64 microseconds) {
	SDL_DelayNS(microseconds * 1000);
}

bool Platform::set_swap_interval(int interval) {
	return SDL_GL_SetSwapInterval(interval);
}

int Platform::swap_interval() {
	int interval = 0;
	SDL_GL_GetSwapInterval(&interval);
	return interval;
}

bool Platform::renderer_supported(RendererType type) {
	switch (type) {
		case RendererType::OpenGL: {
			if (SDL_GetWindowFlags(sdl3_window) & SDL_WINDOW_OPENGL)
				return true;
			configure_gl_attributes();
			auto *probe = SDL_CreateWindow(
				"OpenGL probe", 64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
			if (!probe)
				return false;
			const auto context = SDL_GL_CreateContext(probe);
			if (context)
				SDL_GL_DestroyContext(context);
			SDL_DestroyWindow(probe);
			return context != nullptr;
		}
		case RendererType::Vulkan:
			return SDL_GPUSupportsShaderFormats(SDL_GPU_SHADERFORMAT_SPIRV,
												"vulkan");
		case RendererType::Metal:
			return SDL_GPUSupportsShaderFormats(SDL_GPU_SHADERFORMAT_MSL,
												"metal");
		default:
			return true;
	}
}

std::vector<DisplayInfo> Platform::displays() {
	int						 count = 0;
	auto					*ids   = SDL_GetDisplays(&count);
	std::vector<DisplayInfo> result;
	for (int i = 0; ids && i < count; ++i) {
		const auto	id		= ids[i];
		const auto *desktop = SDL_GetDesktopDisplayMode(id);
		if (!desktop)
			continue;
		const auto *name = SDL_GetDisplayName(id);
		DisplayInfo display{
			id, name ? name : "Display", {desktop->w, desktop->h}, {}};
		int	   mode_count = 0;
		auto **modes	  = SDL_GetFullscreenDisplayModes(id, &mode_count);
		for (int m = 0; modes && m < mode_count; ++m) {
			const Point size{modes[m]->w, modes[m]->h};
			if (std::find(display.resolutions.begin(),
						  display.resolutions.end(),
						  size) == display.resolutions.end())
				display.resolutions.push_back(size);
		}
		SDL_free(modes);
		result.push_back(std::move(display));
	}
	SDL_free(ids);
	const auto primary = SDL_GetPrimaryDisplay();
	const auto first   = std::find_if(result.begin(), result.end(),
									  [primary](const DisplayInfo &display) {
										return display.id == primary;
									  });
	if (first != result.end())
		std::rotate(result.begin(), first, first + 1);
	return result;
}

bool Platform::can_move_between_displays() {
	const auto *driver = SDL_GetCurrentVideoDriver();
	return driver && std::strcmp(driver, "wayland") != 0;
}

WindowState Platform::window_state() {
	WindowState state;
	state.display = SDL_GetDisplayForWindow(sdl3_window);
	get_position(&state.position.x, &state.position.y);
	get_size(&state.size.x, &state.size.y);
	if (SDL_GetWindowFlags(sdl3_window) & SDL_WINDOW_FULLSCREEN) {
		if (const auto *mode = SDL_GetWindowFullscreenMode(sdl3_window)) {
			state.mode = WindowMode::Fullscreen;
			state.size = {mode->w, mode->h};
		} else {
			state.mode = WindowMode::Borderless;
		}
	}
	return state;
}

bool Platform::set_window_state(const WindowState &state,
								bool			   restore_position) {
	const auto previous = window_state();
	const auto display	= state.display ? state.display : previous.display;
	const bool move		= display != previous.display;
	if (move && !can_move_between_displays())
		return false;
	if (state.size.x <= 0 || state.size.y <= 0)
		return false;
	SDL_DisplayMode mode{};
	if (state.mode == WindowMode::Fullscreen &&
		(!SDL_GetClosestFullscreenDisplayMode(display, state.size.x,
											  state.size.y, 0, true, &mode) ||
		 mode.w != state.size.x || mode.h != state.size.y))
		return false;

	// SDL requires leaving fullscreen before moving the window to another
	// display.
	if (previous.mode != WindowMode::Windowed &&
		(!SDL_SetWindowFullscreen(sdl3_window, false) ||
		 !SDL_SyncWindow(sdl3_window)))
		return false;
	if (move && (!SDL_SetWindowPosition(
					 sdl3_window, SDL_WINDOWPOS_CENTERED_DISPLAY(display),
					 SDL_WINDOWPOS_CENTERED_DISPLAY(display)) ||
				 !SDL_SyncWindow(sdl3_window)))
		return false;

	if (state.mode == WindowMode::Windowed) {
		if (!SDL_SetWindowSize(sdl3_window, state.size.x, state.size.y))
			return false;
		if (restore_position && can_move_between_displays() &&
			!SDL_SetWindowPosition(sdl3_window, state.position.x,
								   state.position.y))
			return false;
	} else {
		if (!SDL_SetWindowFullscreenMode(
				sdl3_window,
				state.mode == WindowMode::Fullscreen ? &mode : nullptr) ||
			!SDL_SetWindowFullscreen(sdl3_window, true))
			return false;
	}
	if (!SDL_SyncWindow(sdl3_window))
		return false;
	const auto actual = window_state();
	return actual.display == display && actual.mode == state.mode &&
		   (state.mode == WindowMode::Borderless || actual.size == state.size);
}
