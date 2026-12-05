#include "transition_shader.h"
#include <blah.h>

using namespace Blah;

namespace {
	TextureRef checker() {
		Color pixels[] = {Color::white, Color::purple, Color::purple,
						  Color::white};
		auto  texture  = Texture::create(2, 2, TextureFormat::RGBA,
										 reinterpret_cast<u8 *>(pixels));
		return texture;
	}

	class Radar : public Drawable2D {
	  public:
		std::optional<Rectf> local_bounds() const override {
			return Rectf(-22, -22, 44, 44);
		}

	  protected:
		void on_draw(RenderContext2D &context) override {
			context.circle({0, 0}, 22, Color(0x07342d));
			context.line({0, 0}, {20, 0}, Color(0x00ffff), 2);
		}
		void on_update(float delta) override {
			rotate(delta);
		}
	};

	class Pause : public Scene2D {
	  public:
		Pause() : Scene2D(320, 180) {
		}

	  protected:
		void on_create() override {
			auto &shade = create<Graphics2D>();
			shade.begin_fill(Color(0, 0, 0, 180));
			shade.draw_rect(0, 0, 320, 180);
			shade.begin_fill(Color(0x28455d));
			shade.draw_rounded_rect(Rectf(110, 65, 100, 50), 8);
			create_at<Interactive2D>(10, Rectf(110, 65, 100, 50))
				.on_click([](const PointerEvent &) {
					App::scenes().pop(
						Transition2D::slide(TransitionDirection2D::down, .35f));
				});
		}
	};

	class Demo : public Scene2D {
	  public:
		explicit Demo(bool second) : Scene2D(320, 180), m_second(second) {
		}

	  protected:
		void on_create() override {
			set_background(m_second ? Color(0x251a32) : Color(0x122336));
			const TextureRegion tile(checker());
			auto			   &terrain = create_at<TileMap2D>(-200, Vec2(16));
			for (int x = 0; x < 20; ++x)
				terrain.set_tile(0, x, 9, {tile});
			auto &turret = create_at<Layers2D>(10);
			turret.set_position({100, 80});
			turret.create_at<Radar>(-10);
			auto &lamp = turret.create_at<AnimatedSprite2D>(10);
			lamp.set_position({18, -8});
			lamp.set_scale({5, 5});
			auto clip =
				std::make_shared<AnimationClip2D>(std::vector<SpriteFrame2D>{
					{tile.crop(Rectf(0, 0, 1, 1)), .25, "on"},
					{tile.crop(Rectf(1, 0, 1, 1)), .25, "off"}});
			lamp.add_animation("blink", clip);
			lamp.play("blink");

			auto &marks = create_at<SpriteBatch2D>(20);
			for (int index = 0; index < 14; ++index)
				marks.elements().push_back({tile,
											{25.f + index * 6, 116},
											Vec2(1),
											0,
											Color(0x00ffff)});

			// A second camera renders a standalone scene into the inset's
			// texture.
			m_inset.create_at<Radar>(2).set_position({32, 24});
			auto &camera = m_inset.create<Camera2D>();
			camera.set_logical_size({64, 48});
			camera.set_zoom(1.25f);
			camera.set_anchor({.5f, .5f});
			camera.set_position({32, 24});
			m_inset_camera = camera.handle();
			m_target	   = Target::create(64, 48);
			auto &inset	   = create_at<Sprite2D>(40, m_target->texture(0));
			inset.set_position({224, 18});

			auto &panel = create_at<Graphics2D>(99);
			panel.begin_fill(Color(0x28455d));
			panel.draw_rounded_rect(Rectf(220, 92, 80, 38), 5);
			create_at<Interactive2D>(100, Rectf(220, 92, 80, 38))
				.on_click([](const PointerEvent &) {
					App::scenes().push<Pause>(SceneOptions{true, false, false},
											  Transition2D::crossfade(.25f));
				});
		}
		void on_update(float delta) override {
			m_inset.update(delta);
			if (Input::pressed(Key::Space))
				App::scenes().replace<Demo>(
					Transition2D::shader(example_transition_shader(), .65f),
					!m_second);
		}

	  public:
		void draw_inset() {
			if (m_target)
				m_inset.render(m_target,
							   static_cast<Camera2D *>(m_inset_camera.get()));
		}

	  private:
		bool		   m_second;
		Scene2D		   m_inset{64, 48};
		TargetRef	   m_target;
		ObjectHandle2D m_inset_camera;
	};
} // namespace

int main() {
	Config config;
	config.name		  = "Scene2D";
	config.width	  = 960;
	config.height	  = 540;
	config.on_startup = [] { App::scenes().push<Demo>(false); };
	config.on_render  = [] {
		if (auto *demo = dynamic_cast<Demo *>(App::scenes().find<Demo>().get()))
			demo->draw_inset();
	};
	return App::run(&config) ? 0 : 1;
}
