// SPDX-License-Identifier: GPL-2.0-or-later
#include <obs.h>
#include <windows.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

using namespace std::chrono_literals;

static void check(bool passed, const char *message)
{
	if (!passed) {
		std::fprintf(stderr, "%s\n", message);
		std::exit(1);
	}
}

static void load(const std::string &dll, const std::string &data)
{
	obs_module_t *module = nullptr;
	check(obs_open_module(&module, dll.c_str(), data.c_str()) == MODULE_SUCCESS, dll.c_str());
	check(obs_init_module(module), dll.c_str());
}

static double cpu_seconds()
{
	FILETIME created, exited, kernel, user;
	check(GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user), "GetProcessTimes");
	auto seconds = [](FILETIME t) {
		return ((uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime) / 1e7;
	};
	return seconds(kernel) + seconds(user);
}

int main(int argc, char **argv)
{
	check(argc == 6 || argc == 7, "Usage: benchmark OBS_HOME PLUGIN_DLL INPUT OUTPUT baseline|filter [camera|controls]");
	const std::string home = argv[1];
	const auto binaries = home + "/bin/64bit";
	const std::wstring binaries_wide(binaries.begin(), binaries.end());
	check(AddDllDirectory(binaries_wide.c_str()) != nullptr, "AddDllDirectory");
	const bool enabled = std::string(argv[5]) == "filter";
	const bool camera = argc == 7 && std::string(argv[6]) == "camera";
	const bool controls = enabled && argc == 7;
	check(obs_startup("en-US", nullptr, nullptr), "obs_startup");
	obs_add_data_path((home + "/data/libobs").c_str());
	obs_video_info video{};
	const auto graphics = home + "/bin/64bit/libobs-d3d11.dll";
	video.graphics_module = graphics.c_str();
	video.fps_num = 30;
	video.fps_den = 1;
	video.base_width = video.output_width = 1280;
	video.base_height = video.output_height = 720;
	video.output_format = VIDEO_FORMAT_NV12;
	video.gpu_conversion = true;
	video.colorspace = VIDEO_CS_709;
	video.range = VIDEO_RANGE_PARTIAL;
	check(obs_reset_video(&video) == OBS_VIDEO_SUCCESS, "obs_reset_video");
	obs_audio_info audio{48000, SPEAKERS_STEREO};
	check(obs_reset_audio(&audio), "obs_reset_audio");
	for (const std::string module : {"obs-ffmpeg", "obs-x264"}) {
		const auto dir = home + "/core/" + module;
		load(dir + "/" + module + ".dll", dir + "/data");
	}
	load(argv[2], ".");
	auto *settings = obs_data_create();
	if (camera) {
		const auto dir = home + "/core/win-dshow";
		load(dir + "/win-dshow.dll", dir + "/data");
		obs_data_set_string(settings, "video_device_id", argv[3]);
		obs_data_set_int(settings, "res_type", 1);
		obs_data_set_string(settings, "resolution", "1280x720");
		obs_data_set_int(settings, "frame_interval", 333333);
	} else {
		obs_data_set_string(settings, "local_file", argv[3]);
		obs_data_set_bool(settings, "looping", true);
	}
	auto *source = obs_source_create(camera ? "dshow_input" : "ffmpeg_source", "Benchmark video", settings, nullptr);
	check(source != nullptr, "Video source creation failed");
	obs_data_release(settings);
	auto *filter = obs_source_create("sasameche_face_tracker", "Face Tracker", nullptr, nullptr);
	check(filter != nullptr, "sasameche_face_tracker");
	if (enabled)
		obs_source_filter_add(source, filter);
	obs_set_output_source(0, source);
	if (controls) {
		auto *props = obs_source_properties(filter);
		check(obs_properties_get(props, "zoom") && obs_properties_get(props, "speed") &&
		      obs_properties_get(props, "height") && obs_properties_get(props, "hold"), "Filter properties");
		settings = obs_source_get_settings(filter);
		obs_data_set_double(settings, "zoom", 1.8);
		obs_data_set_int(settings, "speed", 75);
		obs_data_set_int(settings, "height", 10);
		obs_data_set_double(settings, "hold", .5);
		obs_source_update(filter, settings);
		auto *serialized = obs_data_create_from_json(obs_data_get_json(settings));
		auto *restored = obs_source_create("sasameche_face_tracker", "Restored", serialized, nullptr);
		check(restored != nullptr, "Restored filter");
		auto *saved = obs_source_get_settings(restored);
		check(obs_data_get_double(saved, "zoom") == 1.8 && obs_data_get_int(saved, "speed") == 75 &&
		      obs_data_get_int(saved, "height") == 10 && obs_data_get_double(saved, "hold") == .5, "Restored settings");
		obs_data_release(saved);
		obs_source_release(restored);
		obs_data_release(serialized);
		check(obs_property_button_clicked(obs_properties_get(props, "reset"), filter), "Reset button");
		check(obs_data_get_double(settings, "zoom") == 1.5 && obs_data_get_int(settings, "speed") == 50 &&
		      obs_data_get_int(settings, "height") == 0 && obs_data_get_double(settings, "hold") == .8, "Reset values");
		obs_data_release(settings);
		obs_properties_destroy(props);
		std::puts("CHECK properties, settings round trip and reset passed");
	}
	settings = obs_data_create();
	obs_data_set_string(settings, "preset", "veryfast");
	obs_data_set_int(settings, "bitrate", 4500);
	auto *encoder = obs_video_encoder_create("obs_x264", "x264", settings, nullptr);
	check(encoder != nullptr, "obs_x264");
	obs_data_release(settings);
	obs_encoder_set_video(encoder, obs_get_video());
	settings = obs_data_create();
	obs_data_set_string(settings, "path", argv[4]);
	auto *output = obs_output_create("ffmpeg_muxer", "Recording", settings, nullptr);
	check(output != nullptr, "ffmpeg_muxer");
	obs_data_release(settings);
	obs_output_set_video_encoder(output, encoder);
	auto *aac = obs_audio_encoder_create("ffmpeg_aac", "AAC", nullptr, 0, nullptr);
	check(aac != nullptr, "ffmpeg_aac");
	obs_encoder_set_audio(aac, obs_get_audio());
	obs_output_set_audio_encoder(output, aac, 0);
	check(obs_output_start(output), "Recording start failed");
	std::this_thread::sleep_for(2s);
	if (camera)
		check(obs_source_get_width(source) == 1280 && obs_source_get_height(source) == 720, "Camera did not start at 720p");
	const auto start = std::chrono::steady_clock::now();
	const auto cpu = cpu_seconds();
	const auto initial_frames = obs_get_total_frames();
	const auto initial_lag = obs_get_lagged_frames();
	const auto initial_skipped = video_output_get_skipped_frames(obs_get_video());
	std::this_thread::sleep_for(7s);
	if (controls) {
		settings = obs_source_get_settings(filter);
		obs_data_set_double(settings, "zoom", 1.8);
		obs_data_set_int(settings, "speed", 75);
		obs_data_set_int(settings, "height", 10);
		obs_data_set_double(settings, "hold", .5);
		obs_source_update(filter, settings);
		obs_data_release(settings);
	}
	std::this_thread::sleep_for(8s);
	const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
	check(obs_output_active(output), obs_output_get_last_error(output));
	std::printf("RESULT mode=%s elapsed_s=%.3f cpu_s=%.3f frames=%u render_lag=%u skipped=%u\n",
		    argv[5], elapsed, cpu_seconds() - cpu, obs_get_total_frames() - initial_frames,
		    obs_get_lagged_frames() - initial_lag, video_output_get_skipped_frames(obs_get_video()) - initial_skipped);
	obs_output_stop(output);
	for (int i = 0; i < 100 && obs_output_active(output); ++i)
		std::this_thread::sleep_for(50ms);
	check(!obs_output_active(output), "Recording stop timed out");
	obs_output_release(output);
	obs_encoder_release(aac);
	obs_encoder_release(encoder);
	obs_set_output_source(0, nullptr);
	if (enabled)
		obs_source_filter_remove(source, filter);
	obs_source_release(filter);
	obs_source_release(source);
	obs_shutdown();
}
