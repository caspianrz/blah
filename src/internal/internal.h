#pragma once

#include "renderer.h"

#define NOON_ASSERT_RENDERER()                                                 \
	NOON_ASSERT(Noon::Internal::app_renderer(), "Renderer has not been "       \
												"created")
#define NOON_ASSERT_RUNNING()                                                  \
	NOON_ASSERT(Noon::App::is_running(),                                       \
				"The App is not running (call App::run)")

namespace Noon {
	namespace Internal {
		void begin_render_stats();
		void end_render_stats(double cpu_render_ms);
		void record_sprite();
		void record_batch_flush(BatchFlushCause cause);
#ifdef NOON_TEXTURE_ATLASES
		void reset_sprite_assets();
#ifdef NOON_NO_SHARED_PTR
		void trim_sprite_textures();
#endif
#endif
		void	  app_step();
		void	  app_shutdown();
		Renderer *app_renderer();

		void input_init();
		void input_step_state();
		void input_step_bindings();
		void input_shutdown();

		// play_frequency_in_Hz depends on your audio file, 44100 seems to be
		// fine. buffered_samples is clamped to be at least 1024.
		bool audio_init(unsigned play_frequency_in_Hz, int buffered_samples);
		void audio_shutdown();
		void audio_update();
	} // namespace Internal
} // namespace Noon
