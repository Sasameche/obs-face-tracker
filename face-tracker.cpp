// SPDX-License-Identifier: GPL-2.0-or-later
#include <obs-module.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.FaceAnalysis.h>
#include <winrt/Windows.Storage.Streams.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

OBS_DECLARE_MODULE()
MODULE_EXPORT const char *obs_module_description()
{
	return "Local webcam face tracking and smooth cropping";
}

using namespace std::chrono;
using Clock = steady_clock;
using namespace winrt::Windows::Graphics::Imaging;
using namespace winrt::Windows::Media::FaceAnalysis;
using namespace winrt::Windows::Storage::Streams;

struct Sample {
	uint32_t width = 0, height = 0;
	bool flip = false;
	std::vector<uint8_t> pixels;
};

struct Tracking {
	float x = .5f, y = .5f;
	Clock::time_point seen{};
};

struct Filter {
	obs_source_t *source;
	gs_effect_t *effect = nullptr;
	std::mutex mutex;
	std::condition_variable ready;
	Sample pending;
	bool stop = false, busy = false;
	Tracking target;
	uint64_t last_sample = 0;
	unsigned detections = 0, hits = 0;
	float x = .5f, y = .5f, scale = 1.f;
	std::atomic<float> zoom{1.f / .67f}, speed{50.f}, height_offset{0.f}, hold_seconds{.8f};
	std::thread worker;

	explicit Filter(obs_source_t *source_) : source(source_) {}

	void detect()
	{
		try {
			winrt::init_apartment();
			run_detector();
		} catch (const winrt::hresult_error &error) {
			blog(LOG_WARNING, "[face-tracker] Windows detector failed: 0x%08x",
			     static_cast<unsigned>(error.code().value));
		} catch (...) {
			blog(LOG_WARNING, "[face-tracker] Detector stopped");
		}
	}

	void run_detector()
	{
		auto detector = FaceDetector::CreateAsync().get();
		std::unique_lock lock(mutex);
		while (true) {
			ready.wait(lock, [&] { return stop || !pending.pixels.empty(); });
			if (stop)
				return;
			Sample sample = std::move(pending);
			pending = {};
			lock.unlock();
			DataWriter writer;
			writer.WriteBytes(sample.pixels);
			SoftwareBitmap bitmap(BitmapPixelFormat::Gray8, sample.width, sample.height);
			bitmap.CopyFromBuffer(writer.DetachBuffer());
			auto faces = detector.DetectFacesAsync(bitmap).get();
			lock.lock();
			++detections;
			hits += faces.Size() != 0;
			float best = -1.f;
			Tracking next = target;
			const auto now = Clock::now();
			for (const auto &face : faces) {
				const auto box = face.FaceBox();
				const float cx = (box.X + box.Width * .5f) / sample.width;
				float cy = (box.Y + box.Height * .65f) / sample.height;
				if (sample.flip)
					cy = 1.f - cy;
				const float area = float(box.Width) * box.Height / (sample.width * sample.height);
				const float distance = std::hypot(cx - target.x, cy - target.y);
				const float score = now - target.seen < 800ms ? 1.f - distance : area;
				if (score > best) {
					best = score;
					next = {cx, cy, now};
				}
			}
			target = next;
			busy = false;
		}
	}
};

static obs_source_frame *sample_frame(void *data, obs_source_frame *frame)
{
	auto &filter = *static_cast<Filter *>(data);
	if (!frame || !frame->data[0] || frame->width < 32 || frame->height < 32)
		return frame;
	std::unique_lock lock(filter.mutex, std::try_to_lock);
	if (!lock || filter.busy)
		return frame;
	// DirectShow rounds 30 fps timestamps to 100 ns units.
	constexpr uint64_t interval = 99000000;
	const auto timestamp = frame->timestamp;
	if (timestamp >= filter.last_sample && timestamp - filter.last_sample < interval)
		return frame;
	uint32_t stride = 1, offset = 0;
	bool rgb = false;
	switch (frame->format) {
	case VIDEO_FORMAT_I420: case VIDEO_FORMAT_NV12: case VIDEO_FORMAT_I444:
	case VIDEO_FORMAT_I422: case VIDEO_FORMAT_I40A: case VIDEO_FORMAT_I42A:
	case VIDEO_FORMAT_YUVA: case VIDEO_FORMAT_Y800:
		break;
	case VIDEO_FORMAT_UYVY:
		offset = 1;
		[[fallthrough]];
	case VIDEO_FORMAT_YUY2: case VIDEO_FORMAT_YVYU:
		stride = 2;
		break;
	case VIDEO_FORMAT_RGBA: case VIDEO_FORMAT_BGRA: case VIDEO_FORMAT_BGRX:
		stride = 4;
		rgb = true;
		break;
	case VIDEO_FORMAT_BGR3:
		stride = 3;
		rgb = true;
		break;
	default:
		return frame;
	}
	if (frame->linesize[0] < uint64_t(frame->width) * stride)
		return frame;
	auto &sample = filter.pending;
	const auto largest = std::max(frame->width, frame->height);
	sample.width = std::max(32u, uint32_t(uint64_t(frame->width) * 320 / largest));
	sample.height = std::max(32u, uint32_t(uint64_t(frame->height) * 320 / largest));
	sample.flip = frame->flip;
	sample.pixels.resize(sample.width * sample.height);
	for (uint32_t y = 0; y < sample.height; ++y) {
		const auto source_y = size_t(y) * frame->height / sample.height;
		const auto *row = frame->data[0] + source_y * frame->linesize[0];
		for (uint32_t x = 0; x < sample.width; ++x) {
			const auto *pixel = row + size_t(x) * frame->width / sample.width * stride;
			sample.pixels[y * sample.width + x] = rgb
				? uint8_t((pixel[0] + 2 * pixel[1] + pixel[2]) / 4) : pixel[offset];
		}
	}
	filter.last_sample = timestamp;
	filter.busy = true;
	lock.unlock();
	filter.ready.notify_one();
	return frame;
}

static constexpr char shader[] = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform float4 crop;
sampler_state linear_sampler {
	Filter = Linear;
	AddressU = Clamp;
	AddressV = Clamp;
};
struct Vertex {
	float4 pos : POSITION;
	float2 uv : TEXCOORD0;
};
Vertex VS(Vertex v) {
	v.pos = mul(float4(v.pos.xyz, 1.0), ViewProj);
	return v;
}
float4 PS(Vertex v) : TARGET {
	return image.Sample(linear_sampler, crop.xy + v.uv * crop.zw);
}
technique Draw {
	pass {
		vertex_shader = VS(v);
		pixel_shader = PS(v);
	}
}
)";

static void render(void *data, gs_effect_t *)
{
	auto &filter = *static_cast<Filter *>(data);
	if (filter.scale >= .999f) {
		obs_source_skip_video_filter(filter.source);
		return;
	}
	if (!obs_source_process_filter_begin(filter.source, GS_RGBA, OBS_NO_DIRECT_RENDERING))
		return;
	const float half = filter.scale * .5f;
	struct vec4 crop;
	vec4_set(&crop, std::clamp(filter.x, half, 1.f - half) - half,
		 std::clamp(filter.y, half, 1.f - half) - half, filter.scale, filter.scale);
	gs_effect_set_vec4(gs_effect_get_param_by_name(filter.effect, "crop"), &crop);
	obs_source_process_filter_end(filter.source, filter.effect, 0, 0);
}

static void tick(void *data, float seconds)
{
	auto &filter = *static_cast<Filter *>(data);
	Tracking target;
	{
		std::lock_guard lock(filter.mutex);
		target = filter.target;
	}
	const float elapsed = std::max(0.f, seconds);
	const float hold = filter.hold_seconds.load();
	const bool visible = Clock::now() - target.seen < duration<float>(std::max(hold, .12f));
	const float speed = filter.speed.load();
	const float response = .22f * std::pow(3.f, (50.f - speed) / 50.f);
	const float blend = 1.f - std::exp(-elapsed / response);
	const float zoom_blend = 1.f - std::exp(-elapsed / .22f);
	const float crop_size = 1.f / filter.zoom.load();
	filter.x += ((visible ? target.x : .5f) - filter.x) * blend;
	filter.y += ((visible ? target.y + filter.height_offset.load() * crop_size : .5f) - filter.y) * blend;
	filter.scale += ((visible ? crop_size : 1.f) - filter.scale) * zoom_blend;
}

static void defaults(obs_data_t *settings)
{
	obs_data_set_default_double(settings, "zoom", 1.5);
	obs_data_set_default_int(settings, "speed", 50);
	obs_data_set_default_int(settings, "height", 0);
	obs_data_set_default_double(settings, "hold", .8);
}

static void update(void *data, obs_data_t *settings)
{
	auto &filter = *static_cast<Filter *>(data);
	filter.zoom = float(std::clamp(obs_data_get_double(settings, "zoom"), 1.1, 2.5));
	filter.speed = float(std::clamp(obs_data_get_int(settings, "speed"), 0LL, 100LL));
	filter.height_offset = float(std::clamp(obs_data_get_int(settings, "height"), -20LL, 20LL)) / 100.f;
	filter.hold_seconds = float(std::clamp(obs_data_get_double(settings, "hold"), 0., 5.));
}

static bool reset(obs_properties_t *, obs_property_t *, void *data)
{
	if (!data)
		return false;
	auto &filter = *static_cast<Filter *>(data);
	auto *settings = obs_source_get_settings(filter.source);
	obs_data_set_double(settings, "zoom", obs_data_get_default_double(settings, "zoom"));
	obs_data_set_int(settings, "speed", obs_data_get_default_int(settings, "speed"));
	obs_data_set_int(settings, "height", obs_data_get_default_int(settings, "height"));
	obs_data_set_double(settings, "hold", obs_data_get_default_double(settings, "hold"));
	obs_source_update(filter.source, settings);
	obs_data_release(settings);
	return true;
}

static obs_properties_t *properties(void *)
{
	auto *props = obs_properties_create();
	auto *zoom = obs_properties_add_float_slider(props, "zoom", "Zoom", 1.1, 2.5, .05);
	obs_property_float_set_suffix(zoom, " ×");
	auto *speed = obs_properties_add_int_slider(props, "speed", "Rapidité du suivi", 0, 100, 1);
	obs_property_set_long_description(speed, "0 = doux, 100 = réactif.");
	auto *advanced = obs_properties_create();
	auto *height = obs_properties_add_int_slider(advanced, "height", "Hauteur du visage", -20, 20, 1);
	obs_property_int_set_suffix(height, " %");
	obs_property_set_long_description(height, "Une valeur positive remonte le visage dans le cadre.");
	auto *hold = obs_properties_add_float_slider(advanced, "hold", "Délai avant retour au plan large", 0., 5., .1);
	obs_property_float_set_suffix(hold, " s");
	obs_properties_add_group(props, "advanced", "Avancé", OBS_GROUP_NORMAL, advanced);
	obs_properties_add_button(props, "reset", "Rétablir les réglages par défaut", reset);
	return props;
}

static void destroy(void *data)
{
	auto *filter = static_cast<Filter *>(data);
	{
		std::lock_guard lock(filter->mutex);
		filter->stop = true;
	}
	filter->ready.notify_one();
	if (filter->worker.joinable())
		filter->worker.join();
	blog(LOG_INFO, "[face-tracker] analyzed=%u with_face=%u", filter->detections, filter->hits);
	obs_enter_graphics();
	gs_effect_destroy(filter->effect);
	obs_leave_graphics();
	delete filter;
}

static void *create(obs_data_t *settings, obs_source_t *source)
{
	auto *filter = new Filter(source);
	update(filter, settings);
	obs_enter_graphics();
	char *errors = nullptr;
	filter->effect = gs_effect_create(shader, "face-tracker.effect", &errors);
	obs_leave_graphics();
	if (errors) {
		blog(LOG_WARNING, "[face-tracker] Shader: %s", errors);
		bfree(errors);
	}
	if (filter->effect) {
		try {
			filter->worker = std::thread([filter] { filter->detect(); });
			return filter;
		} catch (...) {
			blog(LOG_WARNING, "[face-tracker] Cannot start detector thread");
		}
	}
	destroy(filter);
	return nullptr;
}

bool obs_module_load()
{
	static obs_source_info info{};
	info.id = "sasameche_face_tracker";
	info.type = OBS_SOURCE_TYPE_FILTER;
	info.output_flags = OBS_SOURCE_VIDEO;
	info.get_name = [](void *) { return "Face Tracker - Recadrage auto"; };
	info.create = create;
	info.destroy = destroy;
	info.get_defaults = defaults;
	info.get_properties = properties;
	info.update = update;
	info.filter_video = sample_frame;
	info.video_tick = tick;
	info.video_render = render;
	obs_register_source(&info);
	return true;
}
