#include <blah.h>

#ifdef BLAH_SCENE2D_TEST_SHADER
#include "../../examples/scene2d/transition_shader.h"
#endif

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

using namespace Blah;

#define CHECK(expression)                                                      \
	do {                                                                       \
		if (!(expression)) {                                                   \
			std::cerr << __FILE__ << ':' << __LINE__ << ": " #expression "\n"; \
			std::exit(1);                                                      \
		}                                                                      \
	} while (false)

namespace {
	bool near(Vec2 a, Vec2 b) {
		return glm::length(a - b) < .001f;
	}

	struct Probe : Object2D {
		int *count;
		explicit Probe(int &count) : count(&count) {
			set_position({2, 3});
		}
		void on_destroy() override {
			++*count;
		}
	};

	struct RemoveOnUpdate : Object2D {
		int *count;
		explicit RemoveOnUpdate(int &count) : count(&count) {
		}
		void on_update(float) override {
			CHECK(destroy());
			CHECK(handle().valid());
			CHECK(scene()->move_layer(0, 100));
			CHECK(!scene()->has_layer(100));
			scene()->defer([count = count](Scene2D &owner) {
				owner.create<Probe>(*count);
			});
		}
	};

	void hierarchy() {
		int			   destroyed = 0;
		ObjectHandle2D retained;
		{
			Scene2D scene;
			auto   &parent = scene.create<Probe>(destroyed);
			auto   &child  = parent.create<Probe>(destroyed);
			retained	   = child.handle();
			CHECK(near(child.local_to_world({0, 0}), {4, 6}));
			parent.set_position({100, 200});
			CHECK(near(child.local_to_world({0, 0}), {102, 203}));
			CHECK(!parent.reparent(child));
			CHECK(!scene.reparent(child));
			CHECK(!scene.destroy());
			CHECK(!scene.camera().destroy());
			parent.set_opacity(.5f);
			child.set_opacity(.5f);
			CHECK(child.opacity() == .25f);
			parent.set_visible(false);
			CHECK(!child.visible());
			parent.set_enabled(false);
			CHECK(!child.enabled());
			parent.set_visible(true);
			parent.set_enabled(true);
			CHECK(child.visible());
			CHECK(child.enabled());
			auto &target = scene.create<Container2D>();
			target.set_scale({0, 1});
			CHECK(!child.reparent(target, Reparent2D::keep_world));
			target.set_scale({2, 2});
			child.set_origin({3, 5});
			const auto point = child.local_to_world({7, 9});
			CHECK(child.reparent(target, Reparent2D::keep_world));
			CHECK(near(child.local_to_world({7, 9}), point));
			CHECK(near(child.origin(), {3, 5}));
			CHECK(child.reparent(parent));
			CHECK(parent.destroy());
			CHECK(!retained && destroyed == 2);
			auto &replacement = scene.create<Probe>(destroyed);
			CHECK(!retained && replacement.handle());
			retained			= replacement.handle();
			auto	  &deferred = scene.create<RemoveOnUpdate>(destroyed);
			const auto pending	= deferred.handle();
			scene.update(.1f);
			CHECK(!pending && scene.has_layer(100));
		}
		CHECK(!retained && destroyed == 4);
	}

	void layers_and_input() {
		Scene2D	   scene(100, 100);
		const auto low	= std::numeric_limits<LayerIndex>::min();
		const auto high = std::numeric_limits<LayerIndex>::max();
		auto &bottom = scene.create_at<Interactive2D>(low, Rectf(0, 0, 70, 70));
		auto &upper	 = scene.create_at<Layers2D>(high);
		auto &middle =
			upper.create_at<Interactive2D>(-1000000, Rectf(0, 0, 70, 70));
		auto &top =
			upper.create_at<Interactive2D>(1000000, Rectf(0, 0, 70, 70));
		CHECK(scene.layer_indices() == (std::vector<LayerIndex>{low, 0, high}));
		CHECK(upper.layer_count() == 3);
		CHECK(!scene.move_layer(low, high));
		CHECK(!scene.remove_layer(low));
		CHECK(!scene.set_layer(top, 0));
		int clicked = 0;
		bottom.on_click([&](const auto &) { clicked = 1; });
		middle.on_click([&](const auto &) { clicked = 2; });
		top.on_click([&](const auto &) { clicked = 3; });
		auto click = [&](int expected) {
			Event2D event{EventType2D::press};
			event.screen = {20, 20};
			event.button = MouseButton::Left;
			CHECK(scene.dispatch(event, {100, 100}));
			event.type = EventType2D::release;
			CHECK(scene.dispatch(event, {100, 100}));
			CHECK(clicked == expected);
		};
		click(3);
		CHECK(upper.set_layer_interactive(1000000, false));
		click(2);
		CHECK(upper.set_layer_interactive(1000000, true));
		CHECK(scene.set_layer_alpha(high, .5f) && top.opacity() == .5f);
		CHECK(scene.swap_layers(low, high));
		click(1);
		CHECK(scene.swap_layers(low, high));
		CHECK(upper.merge_layers(1000000, -1000000));
		CHECK(upper.set_layer_sort(-1000000, LayerSort::x_ascending));
		top.set_position({1, 0});
		click(3);
		const auto sorts = scene.statistics().layer_sorts;
		click(3);
		CHECK(scene.statistics().layer_sorts == sorts);
		middle.set_position({2, 0});
		click(2);
		CHECK(scene.statistics().layer_sorts == sorts + 1);
		CHECK(upper.move_layer(-1000000, 90));
		CHECK(upper.clear_layer(90));
		CHECK(upper.remove_layer(90));
		click(1);

		auto &mask	= scene.create_at<Mask2D>(high, Rectf(0, 0, 8, 8));
		auto &field = mask.create<TextInput2D>(Rectf(0, 0, 50, 50));
		click(1);
		Event2D event{EventType2D::press};
		event.screen = {4, 4};
		event.button = MouseButton::Left;
		scene.dispatch(event, {100, 100});
		CHECK(scene.wants_text_input());
		event.type = EventType2D::text;
		event.text = "a\xC3\xA9";
		CHECK(scene.dispatch(event, {100, 100}));
		event.type = EventType2D::key_down;
		event.key  = Key::Backspace;
		CHECK(scene.dispatch(event, {100, 100}));
		CHECK(field.text() == "a");
		event.type				 = EventType2D::composition;
		event.text				 = "候";
		event.composition_start	 = 1;
		event.composition_length = 1;
		CHECK(scene.dispatch(event, {100, 100}));
		CHECK(field.text() == "a" && field.composition() == event.text);
		scene.cancel_input();
		CHECK(!scene.wants_text_input() && field.composition().empty());

		auto &first_touch =
			scene.create_at<Interactive2D>(high, Rectf(0, 0, 10, 10));
		auto &second_touch =
			scene.create_at<Interactive2D>(high, Rectf(12, 0, 10, 10));
		int touch_clicks = 0;
		first_touch.on_click([&](const auto &event) {
			CHECK(event.touch && event.touch_contact == 1);
			++touch_clicks;
		});
		second_touch.on_click([&](const auto &event) {
			CHECK(event.touch && event.touch_contact == 2);
			++touch_clicks;
		});
		Event2D touch{EventType2D::press};
		touch.touch			= true;
		touch.touch_contact = 1;
		touch.screen		= {5, 5};
		CHECK(scene.dispatch(touch, {100, 100}));
		touch.touch_contact = 2;
		touch.screen		= {15, 5};
		CHECK(scene.dispatch(touch, {100, 100}));
		touch.type = EventType2D::release;
		CHECK(scene.dispatch(touch, {100, 100}));
		touch.touch_contact = 1;
		touch.screen		= {5, 5};
		CHECK(scene.dispatch(touch, {100, 100}));
		CHECK(touch_clicks == 2);
	}

	void camera_layout_animation() {
		Scene2D scene(100, 50);
		auto   &camera = scene.camera();
		camera.set_position({10, 20});
		camera.set_viewport(Rectf(30, 40, 120, 120));
		camera.set_zoom(2);
		camera.set_rotation(.5f);
		const Vec2 world{15, 23};
		const auto pixels = camera.world_to_screen(world, {200, 200});
		CHECK(pixels &&
			  near(*camera.screen_to_world(*pixels, {200, 200}), world));
		CHECK(!camera.screen_to_world({30, 41}, {200, 200}));
		camera.set_scale({0, 1});
		CHECK(!camera.view({200, 200}));

		auto		   &flow = scene.create<Flow2D>();
		Flow2D::Options options;
		options.wrap	= true;
		options.maximum = {50, 0};
		options.spacing = {2, 3};
		flow.set_layout(options);
		auto &first	 = flow.create<Interactive2D>(Rectf(0, 0, 30, 8));
		auto &second = flow.create<Interactive2D>(Rectf(0, 0, 30, 12));
		scene.update(0);
		CHECK(near(second.position(), {0, 11}));
		CHECK(near(flow.measure(), {30, 23}));
		const auto layouts = scene.statistics().layout_updates;
		scene.update(0);
		CHECK(scene.statistics().layout_updates == layouts);
		first.set_hit_bounds(Rectf(0, 0, 6, 8));
		scene.update(0);
		CHECK(near(second.position(), {8, 0}));

		auto &player = scene.create<AnimationPlayer2D>();
		auto &target = scene.create<Container2D>();
		player.play(Tween2D::bind(target.handle(), &Object2D::set_position,
								  Vec2(0), Vec2(100, 0), 2));
		scene.update(.5f);
		CHECK(near(target.position(), {25, 0}));
		player.pause();
		scene.update(1);
		CHECK(near(target.position(), {25, 0}));
		CHECK(target.destroy());
		player.pause(false);
		scene.update(3);
		CHECK(!player.playing());

		auto &sprite = scene.create<AnimatedSprite2D>();
		auto  clip =
			std::make_shared<AnimationClip2D>(std::vector<SpriteFrame2D>{
				{{}, .25, "first"}, {{}, .75, "second"}});
		CHECK(sprite.add_animation("cycle", clip));
		std::vector<std::string> frames;
		sprite.on_frame([&](std::size_t, std::string_view event) {
			frames.emplace_back(event);
		});
		CHECK(sprite.play("cycle"));
		scene.update(.25f);
		CHECK(frames == (std::vector<std::string>{"second"}));
		sprite.set_speed(-1);
		scene.update(.5f);
		CHECK(frames ==
			  (std::vector<std::string>{"second", "first", "second"}));
		scene.update(10000);
		CHECK(frames.size() == 259);
	}

	struct Lifecycle : Scene2D {
		std::vector<std::string> &events;
		std::string				  id;
		Lifecycle(std::vector<std::string> &events, std::string id) :
			events(events), id(std::move(id)) {
		}
		void record(const char *event) {
			events.push_back(id + event);
		}
		void on_create() override {
			record(" create");
		}
		void on_enter() override {
			record(" enter");
		}
		void on_exit() override {
			record(" exit");
		}
		void on_pause() override {
			record(" pause");
		}
		void on_resume() override {
			record(" resume");
		}
		void on_update(float) override {
			record(" update");
		}
		void on_destroy() override {
			record(" destroy");
		}
		void on_transition_in_begin() override {
			record(" in begin");
		}
		void on_transition_in_end() override {
			record(" in end");
		}
		void on_transition_out_begin() override {
			record(" out begin");
		}
		void on_transition_out_end() override {
			record(" out end");
		}
	};

	void management() {
		std::vector<std::string> events;
		SceneHandle				 survivor;
		{
			SceneManager manager;
			manager.pop();
			auto base = manager.push<Lifecycle>(events, "base");
			CHECK(base && manager.empty());
			manager.flush();
			CHECK(manager.current().get() == base.get());
			CHECK(events ==
				  (std::vector<std::string>{"base create", "base enter"}));
			events.clear();
			auto overlay = manager.push<Lifecycle>(
				SceneOptions{true, false, false}, Transition2D::crossfade(1),
				events, "overlay");
			manager.flush();
			CHECK(overlay && manager.transitioning());
			CHECK(events ==
				  (std::vector<std::string>{"overlay create", "overlay enter",
											"base out begin",
											"overlay in begin", "base pause"}));
			events.clear();
			manager.update(.5f);
			CHECK(events == (std::vector<std::string>{"overlay update"}));
			manager.pop(Transition2D::slide(TransitionDirection2D::left, .5f));
			manager.update(.5f);
			CHECK(manager.transitioning() && overlay);
			CHECK(std::count(events.begin(), events.end(), "overlay in end") ==
				  1);
			CHECK(std::count(events.begin(), events.end(), "base out end") ==
				  1);
			manager.cancel_transition();
			manager.flush();
			CHECK(!overlay && !manager.transitioning());
			CHECK(std::count(events.begin(), events.end(), "overlay out end") ==
				  0);
			CHECK(std::count(events.begin(), events.end(), "overlay destroy") ==
				  1);
			CHECK(std::count(events.begin(), events.end(), "base resume") == 1);
			survivor = manager.replace<Lifecycle>(Transition2D::instant(),
												  events, "replacement");
			manager.flush();
			CHECK(!base && survivor && !manager.transitioning());
			CHECK(manager.count() == 1);
		}
		CHECK(!survivor);
	}

	struct Rectangle : Drawable2D {
		Rectf bounds;
		Color fill;
		Rectangle(Rectf bounds, Color fill) : bounds(bounds), fill(fill) {
		}
		std::optional<Rectf> local_bounds() const override {
			return bounds;
		}
		void on_draw(RenderContext2D &context) override {
			context.rect(bounds, fill);
		}
	};

	struct GraphicsScene : Scene2D {
		bool overlay;
		explicit GraphicsScene(bool overlay) :
			Scene2D(32, 32), overlay(overlay) {
		}
		void on_create() override {
			if (overlay)
				create<Rectangle>(Rectf(4, 4, 24, 16), Color::green);
			else {
				set_background(Color::red);
				create_at<Rectangle>(100, Rectf(8, 8, 12, 12), Color::blue);
				create_at<Rectangle>(-100, Rectf(0, 0, 12, 12), Color::white);
			}
		}
	};

	void framebuffer() {
		Config config;
		config.name	 = "BLAH Scene2D tests";
		config.width = config.height = 32;
		config.flags				 = 0;
		config.renderer_type		 = RendererType::OpenGL;
		config.automatic_scenes		 = false;
		config.on_render			 = [] {
			SceneManager manager;
			auto		 target = Target::create(32, 32);
			CHECK(target);
			manager.push<GraphicsScene>(false);
			manager.render(target);
			std::vector<Color> colors(32 * 32);
			auto			   pixel = [&](int x, int y) {
				target->texture(0)->get_data(colors.data());
				return colors[y * 32 + x];
			};
			CHECK(pixel(0, 16) == Color::red);
			CHECK(pixel(9, 15) == Color::blue);
			manager.push<GraphicsScene>(SceneOptions{true, false, false},
										Transition2D::crossfade(1), true);
			manager.render(target);
			CHECK(pixel(9, 15) == Color::blue);
			manager.update(.5f);
			manager.render(target);
			const auto mixed = pixel(9, 15);
			CHECK(mixed.b >= 126 && mixed.b <= 129);
			CHECK(mixed.g >= 126 && mixed.g <= 129);
			CHECK(pixel(0, 16) == Color::red);
			manager.update(.5f);
			manager.render(target);
			CHECK(pixel(9, 15) == Color::green);
#ifdef BLAH_SCENE2D_TEST_SHADER
			auto shader = example_transition_shader();
			CHECK(shader);
			manager.pop(Transition2D::shader(shader, 1));
			manager.update(.5f);
			manager.render(target);
			CHECK(pixel(9, 15) == Color::blue);
			CHECK(pixel(24, 15) == Color::green);
#endif
			manager.shutdown();

			Scene2D clipped(32, 32);
			clipped.set_background(Color::red);
			auto &mask = clipped.create_at<Mask2D>(1, Rectf(0, 0, 8, 8));
			mask.set_position({8, 8});
			mask.create<Rectangle>(Rectf(0, 0, 16, 16), Color(0, 0, 255, 128));
			auto &offscreen = clipped.create<Container2D>();
			offscreen.set_position({100, 100});
			offscreen.create<Rectangle>(Rectf(0, 0, 16, 16), Color::green);
			clipped.render(target);
			const auto blended = pixel(10, 32 - 11);
			CHECK(blended.r >= 126 && blended.r <= 128);
			CHECK(blended.b >= 127 && blended.b <= 129);
			CHECK(pixel(20, 32 - 11) == Color::red);
			CHECK(clipped.statistics().culled_subtrees == 1);
			CHECK(clipped.statistics().draw_calls == 1);

			auto &canvas = clipped.create_at<Graphics2D>(3);
			canvas.begin_fill(Color::green);
			CHECK(
				canvas.draw_polygon({{0, 0}, {8, 0}, {8, 8}, {4, 4}, {0, 8}}));
			clipped.render(target);
			CHECK(pixel(2, 32 - 3) == Color::green);
			CHECK(pixel(4, 32 - 8) == Color::red);
			App::exit();
		};
		CHECK(App::run(&config));
	}
} // namespace

int main(int argc, char **) {
	if (argc > 1)
		framebuffer();
	else {
		hierarchy();
		layers_and_input();
		camera_layout_animation();
		management();
	}
}
