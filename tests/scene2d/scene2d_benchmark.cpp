#include <blah.h>

#include <chrono>
#include <fstream>
#include <iostream>
#include <string>

using namespace Blah;

namespace {
	void report_memory() {
#ifdef __linux__
		std::ifstream status("/proc/self/status");
		for (std::string line; std::getline(status, line);)
			if (line.compare(0, 6, "VmHWM:") == 0) {
				std::cout << "Process peak resident memory " << line.substr(6)
						  << '\n';
				break;
			}
#endif
	}

	template<class Action>
	double average_ms(std::size_t repetitions, Action action) {
		const auto start = std::chrono::steady_clock::now();
		for (std::size_t index = 0; index < repetitions; ++index)
			action(index);
		return std::chrono::duration<double, std::milli>(
				   std::chrono::steady_clock::now() - start)
				   .count() /
			   repetitions;
	}

	void objects(std::size_t count) {
		Scene2D	   scene;
		auto	  &group	= scene.create<Container2D>();
		const auto creation = average_ms(1, [&](auto) {
			for (std::size_t index = 0; index < count; ++index)
				group.create<Sprite2D>();
		});
		scene.update(0);
		const auto clean = average_ms(20, [&](auto) { scene.update(.016f); });
		const auto dirty = average_ms(20, [&](auto index) {
			group.set_position(Vec2(float(index + 1)));
			scene.update(.016f);
		});
		std::cout << count << " sprite objects, no textures: create "
				  << creation << " ms, static update " << clean
				  << " ms, dirty subtree update " << dirty << " ms\n";
	}

	void layers() {
		Scene2D	   scene;
		const auto elapsed = average_ms(1, [&](auto) {
			for (int index = -5000; index < 5000; ++index)
				scene.create_at<Container2D>(index * 100003);
		});
		std::cout << scene.layer_count() << " sparse layers: create " << elapsed
				  << " ms\n";
	}

	void depth() {
		Scene2D	  scene;
		Object2D *parent = &scene;
		for (int index = 0; index < 4000; ++index)
			parent = &parent->create<Container2D>();
		scene.update(0);
		const auto elapsed = average_ms(20, [&](auto index) {
			scene.set_position(Vec2(float(index + 1)));
			scene.update(.016f);
		});
		std::cout << "4000-deep hierarchy: dirty update " << elapsed << " ms\n";
	}
} // namespace

namespace {
	struct SolidScene : Scene2D {
		Color color;
		explicit SolidScene(Color color) : Scene2D(640, 360), color(color) {
		}
		void on_create() override {
			set_background(color);
		}
	};

	void gpu_benchmark() {
		Color pixel	  = Color::white;
		auto  texture = Texture::create(1, 1, TextureFormat::RGBA,
										reinterpret_cast<u8 *>(&pixel));
		auto  surface = Target::create(640, 360);
		if (!texture || !surface) {
			std::cerr << "Could not create benchmark resources\n";
			App::exit();
			return;
		}
		const TextureRegion image(texture);
		for (const int count: {1000, 10000, 100000}) {
			Scene2D scene(640, 360);
			for (int index = 0; index < count; ++index)
				scene.create_at<Sprite2D>(1, image).set_position(
					{float(index % 640), float(index / 640)});
			scene.render(surface);
			const auto elapsed =
				average_ms(10, [&](auto) { scene.render(surface); });
			const auto &stats = scene.statistics();
			std::cout << count << " textured sprites: CPU submission "
					  << elapsed << " ms, " << stats.draw_calls << " draws, "
					  << stats.vertices << " vertices, " << stats.indices
					  << " indices\n";
			scene.set_layer_sort(1, LayerSort::x_descending);
			const auto sort = average_ms(10, [&](auto) {
				scene.invalidate_layer_sort(1);
				Event2D event{EventType2D::move};
				event.screen = {1, 1};
				scene.dispatch(event, {640, 360});
			});
			std::cout << count << " layer members: sort and hit scan " << sort
					  << " ms\n";
		}
		Scene2D scene(640, 360);
		auto   &tiles = scene.create_at<TileMap2D>(0, Vec2(8));
		for (int y = -100; y < 100; ++y)
			for (int x = -100; x < 100; ++x)
				tiles.set_tile(0, x, y, {image});
		auto				&emitter = scene.create<Particles2D>();
		Particles2D::Options options;
		options.image	 = image;
		options.extent	 = {180, 90};
		options.capacity = 10000;
		options.shape	 = Particles2D::Shape::rectangle;
		emitter.set_seed(1);
		emitter.set_position({320, 180});
		emitter.set_options(options);
		emitter.burst(options.capacity);
		scene.render(surface);
		const auto combined =
			average_ms(20, [&](auto) { scene.render(surface); });
		std::cout << "40000 tiles, " << tiles.chunk_count() << " chunks, "
				  << emitter.active_particles() << " particles: CPU submission "
				  << combined << " ms, " << scene.statistics().draw_calls
				  << " draws\n";
		SceneManager manager;
		manager.push<SolidScene>(Color::blue);
		manager.flush();
		manager.replace<SolidScene>(Transition2D::crossfade(1), Color::green);
		manager.update(.5);
		manager.render(surface);
		const auto transition =
			average_ms(20, [&](auto) { manager.render(surface); });
		std::cout << "crossfade at 640x360: CPU submission " << transition
				  << " ms, " << manager.statistics().intermediate_targets
				  << " targets\n";
		report_memory();
		App::exit();
	}
} // namespace

int main(int argc, char **) {
	if (argc > 1) {
		Config config;
		config.name			 = "Scene2D benchmark";
		config.flags		 = 0;
		config.renderer_type = RendererType::OpenGL;
		config.on_render	 = gpu_benchmark;
		return App::run(&config) ? 0 : 1;
	}
	for (const auto count: {1000, 10000, 100000})
		objects(count);
	layers();
	depth();
	report_memory();
}
