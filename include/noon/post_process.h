#pragma once

#include <noon/batch.h>

namespace Noon {
	// Captures and applies full-screen effects using Noon's batch shader layout.
	class PostProcess {
	  public:
		// Returns a reusable RGBA target sized to the current drawable. Clear it
		// and render the scene into it before passing its color texture to render().
		TargetRef capture();

		// Runs the materials in order, or copies the source if passes is empty.
		// Intermediate passes use the source resolution. The final pass fills the
		// output target, which defaults to the backbuffer.
		// Pass materials use u_texture, u_texture_sampler, and u_matrix.
		// Returns false for invalid inputs, render target feedback, or allocation failure.
		bool render(const TextureRef &source, const Vector<MaterialRef> &passes = {},
					const TargetRef &output = {});

		// Creates a reusable grayscale pass. Set u_amount to adjust the strength.
		static MaterialRef grayscale(float amount = 1.0f);

		TextureSampler sampler{TextureFilter::Linear, TextureWrap::Clamp, TextureWrap::Clamp};

	  private:
		Batch m_batch;
		TargetRef m_capture;
		TargetRef m_intermediate[2];
	};
}
