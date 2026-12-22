#include "keeper.hpp"
#include "generator.hpp"
#include "sleep.hpp"

#include <pipewire/pipewire.h>
#include <pipewire/extensions/metadata.h>
#include <spa/param/audio/format-utils.h>
#include <spa/param/props.h>
#include <spa/pod/iter.h>
#include <spa/utils/json.h>

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

bool g_verbose = false;

[[gnu::format(printf, 1, 2)]] void Log(const char* format, ...)
{
	if (!g_verbose) { return; }
	va_list args;
	va_start(args, format);
	vfprintf(stderr, format, args);
	va_end(args);
	fputc('\n', stderr);
}

class Keeper;
struct Sink;

struct Session
{
	Keeper& keeper;
	Sink& sink;
	Generator generator;
	std::vector<uint32_t> channel_map;
	pw_stream* stream = nullptr;
	spa_hook listener {};
	uint32_t channels = 0;
	bool failed = false;

	Session(Keeper& keeper, Sink& sink, const StreamConfig& config);
	~Session();
	bool Start();
};

struct Sink
{
	Keeper& keeper;
	uint32_t id;
	pw_node* node = nullptr;
	spa_hook listener {};

	bool has_info = false;
	std::string name, description, nick, device_api, profile, alsa_path, alsa_id, alsa_name;
	bool network = false;
	bool has_routes = false;
	pw_node_state state = PW_NODE_STATE_SUSPENDED;

	std::vector<uint32_t> channel_map;
	std::vector<float> gains;
	float lsb = 1.0f / 8388607;

	std::unique_ptr<Session> session;

	Sink(Keeper& keeper, uint32_t id) : keeper(keeper), id(id) { }

	~Sink()
	{
		session.reset();
		if (node)
		{
			spa_hook_remove(&listener);
			pw_proxy_destroy(reinterpret_cast<pw_proxy*>(node));
		}
	}

	bool IsDigital() const
	{
		for (const std::string* value : { &name, &profile, &alsa_path, &alsa_id, &alsa_name })
		{
			for (const char* word : { "hdmi", "iec958", "spdif", "s/pdif", "digital" })
			{
				if (strcasestr(value->c_str(), word)) { return true; }
			}
		}
		return false;
	}
};

class Keeper
{
public:

	explicit Keeper(const Config& config) : m_config(config) { }

	int Run();
	void ScheduleSync(int delay_ms = 100);
	const Config& GetConfig() const { return m_config; }
	pw_core* GetCore() const { return m_core; }

private:

	Config m_config;
	pw_main_loop* m_loop = nullptr;
	pw_context* m_context = nullptr;
	pw_core* m_core = nullptr;
	pw_registry* m_registry = nullptr;
	pw_metadata* m_metadata = nullptr;
	spa_hook m_core_listener {}, m_registry_listener {}, m_metadata_listener {};
	spa_source* m_sync_timer = nullptr;
	spa_source* m_sleep_timer = nullptr;

	std::map<uint32_t, std::unique_ptr<Sink>> m_sinks;
	std::string m_default_sink;
	std::optional<SessionLock> m_session_lock;
	bool m_sleeping = false;
	bool m_quit = false;

	bool Connect();
	void Disconnect();
	bool IsWanted(const Sink& sink) const;
	void Sync();
	void CheckSleep();
	void Arm(spa_source* timer, int delay_ms, int interval_ms = 0);

	static void OnQuitSignal(void* data, int signal);
	static void OnCoreError(void* data, uint32_t id, int seq, int res, const char* message);
	static void OnGlobal(void* data, uint32_t id, uint32_t permissions, const char* type, uint32_t version, const spa_dict* props);
	static void OnGlobalRemove(void* data, uint32_t id);
	static int OnMetadata(void* data, uint32_t subject, const char* key, const char* type, const char* value);
	static void OnNodeInfo(void* data, const pw_node_info* info);
	static void OnNodeParam(void* data, int seq, uint32_t id, uint32_t index, uint32_t next, const spa_pod* param);
};

// ---------------------------------------------------------------------------------------------------------------------

void OnStreamState(void* data, pw_stream_state, pw_stream_state state, const char* error)
{
	auto& session = *static_cast<Session*>(data);
	Log("Stream '%s': %s%s%s.", session.sink.name.c_str(), pw_stream_state_as_string(state), error ? ": " : "", error ? error : "");

	if (state == PW_STREAM_STATE_ERROR || state == PW_STREAM_STATE_UNCONNECTED)
	{
		session.failed = true;
		session.keeper.ScheduleSync(1000);
	}
}

void OnStreamParam(void* data, uint32_t id, const spa_pod* param)
{
	auto& session = *static_cast<Session*>(data);
	if (id != SPA_PARAM_Format || !param) { return; }

	spa_audio_info_raw info {};
	if (spa_format_audio_raw_parse(param, &info) < 0) { return; }

	session.channels = info.channels;
	if (info.rate) { session.generator.SetSampleRate(info.rate); }
	Log("Stream '%s': %uch %uHz.", session.sink.name.c_str(), info.channels, info.rate);
}

void OnStreamProcess(void* data)
{
	auto& session = *static_cast<Session*>(data);
	if (session.keeper.GetConfig().stream.type == StreamType::None) { return; }

	pw_buffer* buffer = pw_stream_dequeue_buffer(session.stream);
	if (!buffer) { return; }

	spa_data& d = buffer->buffer->datas[0];
	if (d.data && session.channels)
	{
		uint32_t stride = sizeof(float) * session.channels;
		uint32_t frames = d.maxsize / stride;
		if (buffer->requested) { frames = std::min<uint64_t>(frames, buffer->requested); }

		session.generator.Render(static_cast<float*>(d.data), frames, session.channels, session.sink.gains, session.sink.lsb);

		d.chunk->offset = 0;
		d.chunk->stride = stride;
		d.chunk->size = frames * stride;
	}

	pw_stream_queue_buffer(session.stream, buffer);
}

const pw_stream_events stream_events = []
{
	pw_stream_events events {};
	events.version = PW_VERSION_STREAM_EVENTS;
	events.state_changed = OnStreamState;
	events.param_changed = OnStreamParam;
	events.process = OnStreamProcess;
	return events;
}();

Session::Session(Keeper& keeper, Sink& sink, const StreamConfig& config)
	: keeper(keeper), sink(sink), generator(config), channel_map(sink.channel_map) { }

Session::~Session()
{
	if (stream)
	{
		spa_hook_remove(&listener);
		pw_stream_destroy(stream);
	}
}

bool Session::Start()
{
	pw_properties* props = pw_properties_new(
		PW_KEY_MEDIA_TYPE, "Audio",
		PW_KEY_MEDIA_CATEGORY, "Playback",
		PW_KEY_APP_NAME, "Sound Keeper",
		PW_KEY_NODE_NAME, "soundkeeper",
		PW_KEY_NODE_DESCRIPTION, "Sound Keeper",
		PW_KEY_TARGET_OBJECT, sink.name.c_str(),
		PW_KEY_NODE_DONT_RECONNECT, "true",
		"node.dont-fallback", "true",
		"node.dont-move", "true",
		"node.linger", "true",
		PW_KEY_STREAM_DONT_REMIX, "true",
		"state.restore-props", "false",
		"state.restore-target", "false",
		nullptr);

	stream = pw_stream_new(keeper.GetCore(), "Sound Keeper", props);
	if (!stream) { return false; }
	pw_stream_add_listener(stream, &listener, &stream_events, this);

	// The rate is left unset to use the graph rate and avoid resampling.
	spa_audio_info_raw info {};
	info.format = SPA_AUDIO_FORMAT_F32;
	info.channels = std::min<size_t>(channel_map.size(), SPA_AUDIO_MAX_CHANNELS);
	std::copy_n(channel_map.begin(), info.channels, info.position);

	uint8_t pod_buffer[1024];
	spa_pod_builder builder;
	spa_pod_builder_init(&builder, pod_buffer, sizeof(pod_buffer));
	const spa_pod* params[] = { spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info) };

	auto flags = static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS);
	return pw_stream_connect(stream, PW_DIRECTION_OUTPUT, PW_ID_ANY, flags, params, 1) >= 0;
}

// ---------------------------------------------------------------------------------------------------------------------

void Keeper::OnNodeInfo(void* data, const pw_node_info* info)
{
	auto& sink = *static_cast<Sink*>(data);

	if ((info->change_mask & PW_NODE_CHANGE_MASK_PROPS) && info->props)
	{
		auto get = [&](const char* key)
		{
			const char* value = spa_dict_lookup(info->props, key);
			return std::string(value ? value : "");
		};

		sink.name = get(PW_KEY_NODE_NAME);
		sink.description = get(PW_KEY_NODE_DESCRIPTION);
		sink.nick = get(PW_KEY_NODE_NICK);
		sink.device_api = get(PW_KEY_DEVICE_API);
		sink.profile = get("device.profile.name");
		sink.alsa_path = get("api.alsa.path");
		sink.alsa_id = get("alsa.id");
		sink.alsa_name = get("alsa.name");
		sink.network = get("node.network") == "true";
		sink.has_routes = atoi(get("device.routes").c_str()) > 0;
		sink.has_info = true;
	}

	if (info->change_mask & PW_NODE_CHANGE_MASK_STATE)
	{
		sink.state = info->state;
		if (info->state == PW_NODE_STATE_ERROR)
		{
			// The device is likely used exclusively by another program.
			Log("Sink '%s' error: %s.", sink.name.c_str(), info->error ? info->error : "unknown");
			if (sink.session) { sink.session->failed = true; }
			sink.keeper.ScheduleSync(2000);
			return;
		}
	}

	sink.keeper.ScheduleSync();
}

void Keeper::OnNodeParam(void* data, int, uint32_t id, uint32_t, uint32_t, const spa_pod* param)
{
	auto& sink = *static_cast<Sink*>(data);
	if (!param) { return; }

	if (id == SPA_PARAM_Format)
	{
		spa_audio_info_raw info {};
		if (spa_format_audio_raw_parse(param, &info) < 0) { return; }

		switch (info.format)
		{
			case SPA_AUDIO_FORMAT_S16_LE:
			case SPA_AUDIO_FORMAT_S16_BE:
			case SPA_AUDIO_FORMAT_S16P:
				sink.lsb = 1.0f / 32767;
				break;
			default:
				sink.lsb = 1.0f / 8388607;
				break;
		}
		Log("Sink '%s': device format %u, %uHz.", sink.name.c_str(), info.format, info.rate);
	}
	else if (id == SPA_PARAM_Props)
	{
		// softVolumes is only maintained for device routes. Other sinks apply channelVolumes.
		uint32_t volume_key = sink.has_routes ? SPA_PROP_softVolumes : SPA_PROP_channelVolumes;
		if (auto prop = spa_pod_find_prop(param, nullptr, volume_key))
		{
			float values[SPA_AUDIO_MAX_CHANNELS];
			uint32_t count = spa_pod_copy_array(&prop->value, SPA_TYPE_Float, values, SPA_AUDIO_MAX_CHANNELS);
			sink.gains.assign(values, values + count);
		}

		if (auto prop = spa_pod_find_prop(param, nullptr, SPA_PROP_channelMap))
		{
			uint32_t values[SPA_AUDIO_MAX_CHANNELS];
			uint32_t count = spa_pod_copy_array(&prop->value, SPA_TYPE_Id, values, SPA_AUDIO_MAX_CHANNELS);
			if (count) { sink.channel_map.assign(values, values + count); }
			sink.keeper.ScheduleSync();
		}
	}
}

void Keeper::OnGlobal(void* data, uint32_t id, uint32_t, const char* type, uint32_t, const spa_dict* props)
{
	auto& self = *static_cast<Keeper*>(data);
	if (!props) { return; }

	if (strcmp(type, PW_TYPE_INTERFACE_Node) == 0)
	{
		const char* media_class = spa_dict_lookup(props, PW_KEY_MEDIA_CLASS);
		if (!media_class || (strcmp(media_class, "Audio/Sink") != 0 && strcmp(media_class, "Audio/Duplex") != 0)) { return; }

		auto sink = std::make_unique<Sink>(self, id);
		sink->node = static_cast<pw_node*>(pw_registry_bind(self.m_registry, id, type, PW_VERSION_NODE, 0));
		if (!sink->node) { return; }

		static const pw_node_events events = []
		{
			pw_node_events e {};
			e.version = PW_VERSION_NODE_EVENTS;
			e.info = OnNodeInfo;
			e.param = OnNodeParam;
			return e;
		}();
		pw_node_add_listener(sink->node, &sink->listener, &events, sink.get());

		uint32_t ids[] = { SPA_PARAM_Props, SPA_PARAM_Format };
		pw_node_subscribe_params(sink->node, ids, 2);

		self.m_sinks[id] = std::move(sink);
	}
	else if (strcmp(type, PW_TYPE_INTERFACE_Metadata) == 0 && !self.m_metadata)
	{
		const char* name = spa_dict_lookup(props, PW_KEY_METADATA_NAME);
		if (!name || strcmp(name, "default") != 0) { return; }

		self.m_metadata = static_cast<pw_metadata*>(pw_registry_bind(self.m_registry, id, type, PW_VERSION_METADATA, 0));
		if (!self.m_metadata) { return; }

		static const pw_metadata_events events = { PW_VERSION_METADATA_EVENTS, OnMetadata };
		pw_metadata_add_listener(self.m_metadata, &self.m_metadata_listener, &events, &self);
	}
}

void Keeper::OnGlobalRemove(void* data, uint32_t id)
{
	auto& self = *static_cast<Keeper*>(data);
	if (self.m_sinks.erase(id)) { self.ScheduleSync(); }
}

int Keeper::OnMetadata(void* data, uint32_t, const char* key, const char*, const char* value)
{
	auto& self = *static_cast<Keeper*>(data);
	if (key && strcmp(key, "default.audio.sink") != 0) { return 0; }

	// The value is JSON like {"name":"..."}.
	char name[512] = "";
	if (key && value)
	{
		spa_json it[2];
		const char* field;
		spa_json_init(&it[0], value, strlen(value));
		if (spa_json_enter_object(&it[0], &it[1]) > 0)
		{
			char current[64];
			int length;
			while ((length = spa_json_object_next(&it[1], current, sizeof(current), &field)) > 0)
			{
				if (strcmp(current, "name") == 0) { spa_json_parse_stringn(field, length, name, sizeof(name)); }
			}
		}
	}

	self.m_default_sink = name;
	Log("Default sink: '%s'.", name);
	self.ScheduleSync();
	return 0;
}

// ---------------------------------------------------------------------------------------------------------------------

bool Keeper::IsWanted(const Sink& sink) const
{
	if (!sink.has_info || sink.channel_map.empty()) { return false; }
	if (!m_config.allow_remote && sink.network) { return false; }

	bool is_hardware = !sink.device_api.empty();

	switch (m_config.device)
	{
		case DeviceType::Primary: return sink.name == m_default_sink;
		case DeviceType::Marked:  return sink.description.find('!') != std::string::npos || sink.nick.find('!') != std::string::npos;
		case DeviceType::All:     return is_hardware || (m_config.allow_remote && sink.network);
		case DeviceType::Digital: return is_hardware && sink.IsDigital();
		case DeviceType::Analog:  return is_hardware && !sink.IsDigital();
		default:                  return false;
	}
}

void Keeper::Sync()
{
	bool retry = false;

	for (auto& [id, sink] : m_sinks)
	{
		bool wanted = !m_sleeping && IsWanted(*sink);

		if (sink->session && (!wanted || sink->session->failed || sink->session->channel_map != sink->channel_map))
		{
			Log("Stop keeping '%s'.", sink->name.c_str());
			sink->session.reset();
		}

		if (wanted && !sink->session)
		{
			Log("Keep '%s' (%s).", sink->name.c_str(), sink->description.c_str());
			sink->session = std::make_unique<Session>(*this, *sink, m_config.stream);
			if (!sink->session->Start())
			{
				fprintf(stderr, "Unable to start a stream for '%s'.\n", sink->name.c_str());
				sink->session.reset();
				retry = true;
			}
		}
	}

	if (retry) { ScheduleSync(1000); }
}

void Keeper::Arm(spa_source* timer, int delay_ms, int interval_ms)
{
	auto to_timespec = [](int ms) { return timespec { ms / 1000, (ms % 1000) * 1000000L }; };
	timespec value = to_timespec(delay_ms), interval = to_timespec(interval_ms);
	pw_loop_update_timer(pw_main_loop_get_loop(m_loop), timer, &value, &interval, false);
}

void Keeper::ScheduleSync(int delay_ms)
{
	// Debounce to collapse event bursts.
	if (m_sync_timer) { Arm(m_sync_timer, delay_ms); }
}

void Keeper::CheckSleep()
{
	bool sleeping = (m_config.sleep_with_display && IsDisplayOff())
		|| (m_session_lock && m_session_lock->IsLocked());

	if (sleeping != m_sleeping)
	{
		m_sleeping = sleeping;
		Log(sleeping ? "Going to sleep..." : "Waking up...");
		ScheduleSync();
	}
}

void Keeper::OnQuitSignal(void* data, int)
{
	auto& self = *static_cast<Keeper*>(data);
	self.m_quit = true;
	pw_main_loop_quit(self.m_loop);
}

void Keeper::OnCoreError(void* data, uint32_t id, int, int res, const char* message)
{
	auto& self = *static_cast<Keeper*>(data);
	Log("PipeWire error on object %u: %s.", id, message);
	if (id == PW_ID_CORE && res == -EPIPE) { pw_main_loop_quit(self.m_loop); }
}

bool Keeper::Connect()
{
	m_core = pw_context_connect(m_context, nullptr, 0);
	if (!m_core) { return false; }

	static const pw_core_events core_events = []
	{
		pw_core_events e {};
		e.version = PW_VERSION_CORE_EVENTS;
		e.error = OnCoreError;
		return e;
	}();
	pw_core_add_listener(m_core, &m_core_listener, &core_events, this);

	static const pw_registry_events registry_events = { PW_VERSION_REGISTRY_EVENTS, OnGlobal, OnGlobalRemove };
	m_registry = pw_core_get_registry(m_core, PW_VERSION_REGISTRY, 0);
	pw_registry_add_listener(m_registry, &m_registry_listener, &registry_events, this);

	return true;
}

void Keeper::Disconnect()
{
	m_sinks.clear();
	m_default_sink.clear();

	if (m_metadata)
	{
		spa_hook_remove(&m_metadata_listener);
		pw_proxy_destroy(reinterpret_cast<pw_proxy*>(m_metadata));
		m_metadata = nullptr;
	}
	if (m_registry)
	{
		spa_hook_remove(&m_registry_listener);
		pw_proxy_destroy(reinterpret_cast<pw_proxy*>(m_registry));
		m_registry = nullptr;
	}
	if (m_core)
	{
		spa_hook_remove(&m_core_listener);
		pw_core_disconnect(m_core);
		m_core = nullptr;
	}
}

int Keeper::Run()
{
	m_loop = pw_main_loop_new(nullptr);
	if (!m_loop) { return 1; }
	pw_loop* loop = pw_main_loop_get_loop(m_loop);

	pw_loop_add_signal(loop, SIGINT, OnQuitSignal, this);
	pw_loop_add_signal(loop, SIGTERM, OnQuitSignal, this);

	m_context = pw_context_new(loop, nullptr, 0);
	if (!m_context) { return 1; }

	m_sync_timer = pw_loop_add_timer(loop, [](void* data, uint64_t) { static_cast<Keeper*>(data)->Sync(); }, this);

	if (m_config.sleep_with_lock) { m_session_lock.emplace(); }
	if (m_config.sleep_with_display || m_config.sleep_with_lock)
	{
		m_sleep_timer = pw_loop_add_timer(loop, [](void* data, uint64_t) { static_cast<Keeper*>(data)->CheckSleep(); }, this);
		Arm(m_sleep_timer, 1, 1000);
	}

	auto reconnect = pw_loop_add_timer(loop, [](void* data, uint64_t)
	{
		pw_main_loop_quit(static_cast<Keeper*>(data)->m_loop);
	}, this);

	while (!m_quit)
	{
		bool connected = Connect();
		if (connected) { pw_main_loop_run(m_loop); }
		Disconnect();

		if (!m_quit)
		{
			Log("Waiting for PipeWire...");
			Arm(reconnect, 1000);
			pw_main_loop_run(m_loop);
		}
	}

	pw_context_destroy(m_context);
	pw_main_loop_destroy(m_loop);
	return 0;
}

} // namespace

int RunKeeper(const Config& config, bool verbose)
{
	g_verbose = verbose;
	pw_init(nullptr, nullptr);
	int result = Keeper(config).Run();
	pw_deinit();
	return result;
}
