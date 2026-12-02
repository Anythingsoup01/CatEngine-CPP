#include "cepch.h" // IWYU pragma: keep

#include "AudioEngine.h"
#include "AudioClip.h"

#include "CatEngine/Project/Project.h"

#include <miniaudio.h>

#include <atomic>
#include <unordered_map>

namespace CatEngine {

// ---- A bus's meter: passes the sound through, remembering its loudest sample per side ----------

struct MeterNode {
  ma_node_base Base; // (first: miniaudio hands this node back as a ma_node*)
  ma_uint32 Channels = 2;
  std::atomic<float> Peak[2] = {0.0f, 0.0f};
};

static void MeterProcess(ma_node *node, const float **in, ma_uint32 *inFrames, float **out, ma_uint32 *outFrames) {
  auto *meter = reinterpret_cast<MeterNode *>(node);
  const ma_uint32 frames = std::min(*inFrames, *outFrames);
  const ma_uint32 channels = meter->Channels;
  ma_copy_pcm_frames(out[0], in[0], frames, ma_format_f32, channels);
  float peak[2] = {0.0f, 0.0f};
  for (ma_uint32 f = 0; f < frames; ++f)
    for (ma_uint32 c = 0; c < channels; ++c) {
      const float v = std::abs(in[0][f * channels + c]);
      float &side = peak[c == 0 ? 0 : 1];
      side = std::max(side, v);
    }
  if (channels == 1)
    peak[1] = peak[0];
  for (int side = 0; side < 2; ++side) {
    float old = meter->Peak[side].load(std::memory_order_relaxed);
    while (peak[side] > old && !meter->Peak[side].compare_exchange_weak(old, peak[side], std::memory_order_relaxed)) {
    }
  }
  *outFrames = frames;
  *inFrames = frames;
}

static ma_node_vtable s_MeterVTable = {MeterProcess, nullptr, 1, 1, 0};

// ---- State -------------------------------------------------------------------------------------

struct BusNodes {
  ma_sound_group Group{};
  MeterNode Meter;
};

struct Sound {
  std::unique_ptr<ma_sound> Handle;
  std::string Bus;
};

struct AudioState {
  ma_engine Engine{};
  AudioMixerSettings Applied;
  bool HasApplied = false;
  std::unordered_map<std::string, std::unique_ptr<BusNodes>> Buses;
  std::unordered_map<std::string, float> VolumeOverride; // (from scripts)
  std::unordered_map<std::string, bool> MuteOverride;
  std::unordered_map<AudioEngine::SoundID, Sound> Sounds;
  AudioEngine::SoundID NextID = 1;
  std::unique_ptr<ma_sound> Preview;
  std::filesystem::path PreviewPath;
};
static AudioState *s_Audio = nullptr;

bool AudioEngine::Init() {
  CE_PROFILE_FUNCTION();
  if (s_Audio)
    return true;
  auto *state = new AudioState();
  if (ma_engine_init(nullptr, &state->Engine) != MA_SUCCESS) {
    CE_API_WARN("Audio: no output device; sound is off.");
    delete state;
    return false;
  }
  s_Audio = state;
  Update(); // (the default mixer until a project's is read)
  return true;
}

static void DestroyBuses() {
  for (auto &[name, bus] : s_Audio->Buses) {
    ma_sound_group_uninit(&bus->Group); // (detaches whatever plays into it)
    ma_node_uninit(&bus->Meter.Base, nullptr);
  }
  s_Audio->Buses.clear();
}

void AudioEngine::Shutdown() {
  CE_PROFILE_FUNCTION();
  if (!s_Audio)
    return;
  StopPreview();
  for (auto &[id, sound] : s_Audio->Sounds)
    ma_sound_uninit(sound.Handle.get());
  s_Audio->Sounds.clear();
  DestroyBuses();
  ma_engine_uninit(&s_Audio->Engine);
  delete s_Audio;
  s_Audio = nullptr;
}

bool AudioEngine::IsAvailable() { return s_Audio != nullptr; }

// ---- The mixer graph --------------------------------------------------------------------------

static BusNodes *FindBus(const std::string &name) {
  auto it = s_Audio->Buses.find(name);
  if (it != s_Audio->Buses.end())
    return it->second.get();
  it = s_Audio->Buses.find("Master");
  return it != s_Audio->Buses.end() ? it->second.get() : nullptr;
}

// Where a bus sends its sound: its Output if that exists and doesn't lead back to it, else Master.
static std::string OutputOf(const AudioMixerSettings &mixer, const AudioBus &bus) {
  if (bus.Name == "Master")
    return "";
  std::string next = bus.Output;
  for (size_t guard = 0; guard <= mixer.Buses.size(); ++guard) {
    const AudioBus *b = mixer.Find(next);
    if (!b || b->Name == bus.Name)
      return "Master";
    if (b->Name == "Master")
      return bus.Output;
    next = b->Output;
  }
  return "Master";
}

static void ApplyLevels(const AudioMixerSettings &mixer) {
  // Solo: with any bus soloed, only soloed buses, the ones they feed and the ones feeding them play.
  bool anySolo = false;
  for (const AudioBus &b : mixer.Buses)
    anySolo |= b.Solo;
  auto feeds = [&](const AudioBus &from, const std::string &to) { // from -> ... -> to
    std::string next = OutputOf(mixer, from);
    for (size_t guard = 0; !next.empty() && guard <= mixer.Buses.size(); ++guard) {
      if (next == to)
        return true;
      const AudioBus *b = mixer.Find(next);
      next = b ? OutputOf(mixer, *b) : "";
    }
    return false;
  };
  for (const AudioBus &b : mixer.Buses) {
    BusNodes *nodes = s_Audio->Buses.count(b.Name) ? s_Audio->Buses[b.Name].get() : nullptr;
    if (!nodes)
      continue;
    bool audible = true;
    if (anySolo && b.Name != "Master" && !b.Solo) {
      audible = false;
      for (const AudioBus &other : mixer.Buses)
        if (other.Solo && (feeds(other, b.Name) || feeds(b, other.Name)))
          audible = true;
    }
    const auto muteOverride = s_Audio->MuteOverride.find(b.Name);
    if (muteOverride != s_Audio->MuteOverride.end() ? muteOverride->second : b.Mute)
      audible = false;
    const auto volumeOverride = s_Audio->VolumeOverride.find(b.Name);
    const float db = volumeOverride != s_Audio->VolumeOverride.end() ? volumeOverride->second : b.VolumeDb;
    ma_sound_group_set_volume(&nodes->Group, audible ? AudioMixerSettings::ToLinear(db) : 0.0f);
    ma_sound_group_set_pan(&nodes->Group, std::clamp(b.Pan, -1.0f, 1.0f));
  }
}

static void Rebuild(const AudioMixerSettings &mixer) {
  CE_PROFILE_FUNCTION();
  DestroyBuses();
  ma_engine &engine = s_Audio->Engine;
  ma_uint32 channels = ma_engine_get_channels(&engine);
  for (const AudioBus &b : mixer.Buses) {
    if (b.Name.empty() || s_Audio->Buses.count(b.Name))
      continue;
    auto nodes = std::make_unique<BusNodes>();
    if (ma_sound_group_init(&engine, MA_SOUND_FLAG_NO_SPATIALIZATION, nullptr, &nodes->Group) != MA_SUCCESS)
      continue;
    nodes->Meter.Channels = channels;
    ma_node_config config = ma_node_config_init();
    config.vtable = &s_MeterVTable;
    config.pInputChannels = &channels;
    config.pOutputChannels = &channels;
    if (ma_node_init(ma_engine_get_node_graph(&engine), &config, nullptr, &nodes->Meter.Base) != MA_SUCCESS) {
      ma_sound_group_uninit(&nodes->Group);
      continue;
    }
    ma_node_attach_output_bus(&nodes->Group, 0, &nodes->Meter.Base, 0);
    s_Audio->Buses[b.Name] = std::move(nodes);
  }
  if (!s_Audio->Buses.count("Master")) { // (always one: a settings file without it)
    AudioMixerSettings fallback;
    if (mixer.Find("Master") == nullptr) {
      fallback.Buses.insert(fallback.Buses.end(), mixer.Buses.begin(), mixer.Buses.end());
      Rebuild(fallback);
      return;
    }
  }
  for (const AudioBus &b : mixer.Buses) {
    BusNodes *nodes = s_Audio->Buses.count(b.Name) ? s_Audio->Buses[b.Name].get() : nullptr;
    if (!nodes)
      continue;
    const std::string output = OutputOf(mixer, b);
    BusNodes *target = output.empty() ? nullptr : FindBus(output);
    if (target && target != nodes)
      ma_node_attach_output_bus(&nodes->Meter.Base, 0, &target->Group, 0);
    else
      ma_node_attach_output_bus(&nodes->Meter.Base, 0, ma_engine_get_endpoint(&engine), 0);
  }
  // What was playing keeps playing, into the rebuilt buses.
  for (auto &[id, sound] : s_Audio->Sounds)
    if (BusNodes *bus = FindBus(sound.Bus))
      ma_node_attach_output_bus(sound.Handle.get(), 0, &bus->Group, 0);
  if (s_Audio->Preview)
    if (BusNodes *master = FindBus("Master"))
      ma_node_attach_output_bus(s_Audio->Preview.get(), 0, &master->Group, 0);
  ApplyLevels(mixer);
}

static bool SameStructure(const AudioMixerSettings &a, const AudioMixerSettings &b) {
  if (a.Buses.size() != b.Buses.size())
    return false;
  for (size_t i = 0; i < a.Buses.size(); ++i)
    if (a.Buses[i].Name != b.Buses[i].Name || a.Buses[i].Output != b.Buses[i].Output)
      return false;
  return true;
}

void AudioEngine::Update() {
  CE_PROFILE_FUNCTION();
  if (!s_Audio)
    return;
  ReapOneShots();
  const AudioMixerSettings &mixer = Project::GetActive() ? Project::GetConfig().Audio : AudioMixerSettings{};
  if (!s_Audio->HasApplied || !SameStructure(mixer, s_Audio->Applied)) {
    Rebuild(mixer);
  } else if (!(mixer == s_Audio->Applied)) {
    ApplyLevels(mixer);
  } else {
    return;
  }
  s_Audio->Applied = mixer;
  s_Audio->HasApplied = true;
}

glm::vec2 AudioEngine::TakePeak(const std::string &bus) {
  if (!s_Audio)
    return glm::vec2(0.0f);
  auto it = s_Audio->Buses.find(bus);
  if (it == s_Audio->Buses.end())
    return glm::vec2(0.0f);
  MeterNode &meter = it->second->Meter;
  return {meter.Peak[0].exchange(0.0f), meter.Peak[1].exchange(0.0f)};
}

void AudioEngine::SetBusVolume(const std::string &bus, float db) {
  if (!s_Audio)
    return;
  s_Audio->VolumeOverride[bus] = std::clamp(db, AudioMixerSettings::kMinDb, AudioMixerSettings::kMaxDb);
  ApplyLevels(s_Audio->Applied);
}

float AudioEngine::GetBusVolume(const std::string &bus) {
  if (!s_Audio)
    return 0.0f;
  if (auto it = s_Audio->VolumeOverride.find(bus); it != s_Audio->VolumeOverride.end())
    return it->second;
  const AudioBus *b = s_Audio->Applied.Find(bus);
  return b ? b->VolumeDb : 0.0f;
}

void AudioEngine::SetBusMute(const std::string &bus, bool mute) {
  if (!s_Audio)
    return;
  s_Audio->MuteOverride[bus] = mute;
  ApplyLevels(s_Audio->Applied);
}

void AudioEngine::ResetBusOverrides() {
  if (!s_Audio)
    return;
  s_Audio->VolumeOverride.clear();
  s_Audio->MuteOverride.clear();
  ApplyLevels(s_Audio->Applied);
}

// ---- Sounds -----------------------------------------------------------------------------------

static ma_sound *Get(AudioEngine::SoundID id) {
  if (!s_Audio)
    return nullptr;
  auto it = s_Audio->Sounds.find(id);
  return it != s_Audio->Sounds.end() ? it->second.Handle.get() : nullptr;
}

static ma_uint32 LoadFlags(const std::filesystem::path &file) {
  std::error_code ec;
  const auto size = std::filesystem::file_size(file, ec);
  // Short sounds are decoded up front (and shared); long ones (music) stream from disk.
  return (!ec && size > 2u * 1024u * 1024u) ? MA_SOUND_FLAG_STREAM : MA_SOUND_FLAG_DECODE;
}

AudioEngine::SoundID AudioEngine::CreateSound(const std::filesystem::path &file, const std::string &bus, bool spatial) {
  CE_PROFILE_FUNCTION();
  if (!s_Audio || file.empty())
    return 0;
  BusNodes *nodes = FindBus(bus);
  auto handle = std::make_unique<ma_sound>();
  const ma_uint32 flags = LoadFlags(file) | (spatial ? 0 : MA_SOUND_FLAG_NO_SPATIALIZATION);
  if (ma_sound_init_from_file(&s_Audio->Engine, file.string().c_str(), flags, nodes ? &nodes->Group : nullptr, nullptr,
                              handle.get()) != MA_SUCCESS) {
    CE_API_WARN("Audio: couldn't play '{}'", file.string());
    return 0;
  }
  const SoundID id = s_Audio->NextID++;
  s_Audio->Sounds[id] = {std::move(handle), bus};
  return id;
}

void AudioEngine::DestroySound(SoundID id) {
  if (!s_Audio)
    return;
  auto it = s_Audio->Sounds.find(id);
  if (it == s_Audio->Sounds.end())
    return;
  ma_sound_uninit(it->second.Handle.get());
  s_Audio->Sounds.erase(it);
}

void AudioEngine::Play(SoundID id) {
  if (ma_sound *s = Get(id)) {
    if (ma_sound_at_end(s))
      ma_sound_seek_to_pcm_frame(s, 0);
    ma_sound_start(s);
  }
}
void AudioEngine::Pause(SoundID id) {
  if (ma_sound *s = Get(id))
    ma_sound_stop(s);
}
void AudioEngine::Stop(SoundID id) {
  if (ma_sound *s = Get(id)) {
    ma_sound_stop(s);
    ma_sound_seek_to_pcm_frame(s, 0);
  }
}
bool AudioEngine::IsPlaying(SoundID id) {
  ma_sound *s = Get(id);
  return s && ma_sound_is_playing(s);
}
void AudioEngine::SetVolume(SoundID id, float linear) {
  if (ma_sound *s = Get(id))
    ma_sound_set_volume(s, std::max(linear, 0.0f));
}
void AudioEngine::SetPitch(SoundID id, float pitch) {
  if (ma_sound *s = Get(id))
    ma_sound_set_pitch(s, std::max(pitch, 0.01f));
}
void AudioEngine::SetLooping(SoundID id, bool loop) {
  if (ma_sound *s = Get(id))
    ma_sound_set_looping(s, loop);
}
void AudioEngine::SetPosition(SoundID id, const glm::vec3 &p) {
  if (ma_sound *s = Get(id))
    ma_sound_set_position(s, p.x, p.y, p.z);
}
void AudioEngine::SetRange(SoundID id, float minDistance, float maxDistance) {
  if (ma_sound *s = Get(id)) {
    ma_sound_set_min_distance(s, std::max(minDistance, 0.01f));
    ma_sound_set_max_distance(s, std::max(maxDistance, minDistance + 0.01f));
  }
}
void AudioEngine::SetBus(SoundID id, const std::string &bus) {
  if (!s_Audio)
    return;
  auto it = s_Audio->Sounds.find(id);
  if (it == s_Audio->Sounds.end() || it->second.Bus == bus)
    return;
  it->second.Bus = bus;
  if (BusNodes *nodes = FindBus(bus))
    ma_node_attach_output_bus(it->second.Handle.get(), 0, &nodes->Group, 0);
}
float AudioEngine::GetCursor(SoundID id) {
  float seconds = 0.0f;
  if (ma_sound *s = Get(id))
    ma_sound_get_cursor_in_seconds(s, &seconds);
  return seconds;
}

void AudioEngine::PlayOneShot(const std::filesystem::path &file, const std::string &bus, float volume) {
  if (!s_Audio || file.empty())
    return;
  // (miniaudio's own inline sounds free themselves; the volume goes through a throwaway sound)
  if (volume >= 0.999f) {
    BusNodes *nodes = FindBus(bus);
    ma_engine_play_sound(&s_Audio->Engine, file.string().c_str(), nodes ? &nodes->Group : nullptr);
    return;
  }
  const SoundID id = CreateSound(file, bus, false);
  if (id == 0)
    return;
  SetVolume(id, volume);
  Play(id);
  OneShots().push_back(id); // (freed once it's done: ReapOneShots, from Update)
}

std::vector<AudioEngine::SoundID> &AudioEngine::OneShots() {
  static std::vector<SoundID> s_List;
  return s_List;
}

void AudioEngine::ReapOneShots() {
  auto &list = OneShots();
  std::erase_if(list, [](SoundID id) {
    ma_sound *s = Get(id);
    if (s && ma_sound_is_playing(s))
      return false;
    DestroySound(id);
    return true;
  });
}

void AudioEngine::SetListener(const glm::vec3 &p, const glm::vec3 &forward, const glm::vec3 &up) {
  if (!s_Audio)
    return;
  ma_engine_listener_set_position(&s_Audio->Engine, 0, p.x, p.y, p.z);
  ma_engine_listener_set_direction(&s_Audio->Engine, 0, forward.x, forward.y, forward.z);
  ma_engine_listener_set_world_up(&s_Audio->Engine, 0, up.x, up.y, up.z);
}

// ---- Preview ----------------------------------------------------------------------------------

void AudioEngine::PlayPreview(const std::filesystem::path &file) {
  if (!s_Audio)
    return;
  StopPreview();
  auto handle = std::make_unique<ma_sound>();
  BusNodes *master = FindBus("Master");
  if (ma_sound_init_from_file(&s_Audio->Engine, file.string().c_str(), MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_NO_SPATIALIZATION,
                              master ? &master->Group : nullptr, nullptr, handle.get()) != MA_SUCCESS)
    return;
  ma_sound_start(handle.get());
  s_Audio->Preview = std::move(handle);
  s_Audio->PreviewPath = file;
}

void AudioEngine::StopPreview() {
  if (!s_Audio || !s_Audio->Preview)
    return;
  ma_sound_uninit(s_Audio->Preview.get());
  s_Audio->Preview.reset();
  s_Audio->PreviewPath.clear();
}

bool AudioEngine::IsPreviewing(const std::filesystem::path &file) {
  return s_Audio && s_Audio->Preview && s_Audio->PreviewPath == file && ma_sound_is_playing(s_Audio->Preview.get());
}

// ---- Clips ------------------------------------------------------------------------------------

Ref<AudioClip> AudioClip::Load(const std::filesystem::path &path) {
  CE_PROFILE_FUNCTION();
  ma_decoder decoder;
  if (ma_decoder_init_file(path.string().c_str(), nullptr, &decoder) != MA_SUCCESS) {
    CE_API_WARN("Audio: '{}' isn't a sound file that can be read (WAV, MP3 or FLAC)", path.string());
    return nullptr;
  }
  ma_uint64 frames = 0;
  ma_decoder_get_length_in_pcm_frames(&decoder, &frames);
  Ref<AudioClip> clip = CreateRef<AudioClip>();
  clip->m_Path = path;
  clip->m_SampleRate = decoder.outputSampleRate;
  clip->m_Channels = decoder.outputChannels;
  clip->m_Duration = decoder.outputSampleRate ? (float)((double)frames / decoder.outputSampleRate) : 0.0f;
  ma_decoder_uninit(&decoder);
  return clip;
}

} // namespace CatEngine
