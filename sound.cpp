#include "comm.h"
#include "sound.h"
#include "state.h"

#include <algorithm>
#include <atomic>
#include <cmath>

extern nc2k_states_t nc2k_states;

static SDL_AudioDeviceID g_audio_device = 0;
static SDL_AudioDeviceID g_capture_device = 0;
static deque<int16_t> g_mic_queue;
static float g_mic_env = 1280.0f;
static void SDLCALL mic_capture_cb(void* userdata, Uint8* stream, int len);
static FILE *audio_dump_fp; //for dump data
/*
=============
beeper
=============
*/
struct BeeperSignal{
    long long cycle;
    int value;
};

template <typename T, uint32_t N>
class SpscRing {
    static_assert((N & (N - 1)) == 0, "N must be power of two");
    T buf_[N];
    std::atomic<uint32_t> write_idx_{0};
    std::atomic<uint32_t> read_idx_{0};
public:
    uint32_t size() const {
        return write_idx_.load(std::memory_order_acquire) - read_idx_.load(std::memory_order_acquire);
    }
    bool empty() const { return size() == 0; }
    bool push(T v, uint32_t limit = N) {
        uint32_t w = write_idx_.load(std::memory_order_relaxed);
        if (w - read_idx_.load(std::memory_order_acquire) >= limit) return false;
        buf_[w & (N - 1)] = v;
        write_idx_.store(w + 1, std::memory_order_release);
        return true;
    }
    bool pop(T& out) {
        uint32_t r = read_idx_.load(std::memory_order_relaxed);
        if (r == write_idx_.load(std::memory_order_acquire)) return false;
        out = buf_[r & (N - 1)];
        read_idx_.store(r + 1, std::memory_order_release);
        return true;
    }
};

static BeeperSignal last_beeper{};
static SpscRing<signed short, 4096> sound_stream_beeper;
/*buffer to SDL_QueueAudio */
//static vector<signed short> beeper_buffer; 

/*filter out DC signal*/
double filter_beeper(double in){
	static double cuttmp=-8000;
	static double cutoff=2.0*3.141592654*40/BEEPER_AUDIO_HZ;
	double val=in-cuttmp;
	cuttmp+=cutoff*val;
	return val;
}
/*
double filter_dsp(double in){
	static double cuttmp=0;
	static double cutoff=2.0*3.141592654*40/DSP_AUDIO_HZ;
	double val=in-cuttmp;
	cuttmp+=cutoff*val;
	return val;
}*/
/*
==============
dsp
==============
*/

static SpscRing<signed short, 2048> sound_stream_dsp_host;
/*
static long long last_audio_queue_check_time=0;
static long long last_audio_queue_increase_time=0;
static int target_audio_queue_size_shrink_thres=2000;
static int target_audio_queue_size=10000;
static int target_audio_queue_size_min=5000;
static int target_audio_queue_size_max=20000;
static int min_audio_queue_size_observed=int_inf;*/


void manipulate_beeper(int a){
    long long current_cycle=nc2k_states.cycles;
	//note: (BEEPER_AUDIO_HZ+20) is to make it a bit larger, so that queue will not drain because of clock mismatch
    int CYCLES_SECOND_adjusted= CYCLES_SECOND;
    /*if(fast_forward && fast_forward_limit!=0){
        CYCLES_SECOND_adjusted= CYCLES_SECOND*fast_forward_limit;
    }else if(speed_multiplier!=1.0){
        CYCLES_SECOND_adjusted= CYCLES_SECOND*speed_multiplier;
    }*/
    CYCLES_SECOND_adjusted= int(CYCLES_SECOND*speed_multiplier);
    long long samples_start=last_beeper.cycle*(BEEPER_AUDIO_HZ+20)/(CYCLES_SECOND_adjusted);
    long long samples_end=current_cycle*(BEEPER_AUDIO_HZ+20)/(CYCLES_SECOND_adjusted);
    //printf("%lld, %d  %lld %lld\n",current_cycle -last_beeper.cycle, nc1020_states.cycles, samples_start,samples_end);
    last_beeper.cycle=current_cycle;

    if(samples_end>samples_start){
        for(int i=0;i<(samples_end-samples_start);i++){
            if(!sound_stream_beeper.push(4000*last_beeper.value)) break;
        }
    }

    last_beeper.value=a;
}

void beeper_on_io_write(int a){
    if (a!=last_beeper.value){
        long long current_cycle=nc2k_states.cycles;
        //printf("%lld %lld, %d!!!!!!!!!!!\n",current_cycle, last_beeper.cycle, a);
    }
    manipulate_beeper(a);
}

void post_cpu_run_sound_handling(){
    manipulate_beeper(last_beeper.value);
}

/*
void init_audio_dump_file(){
     audio_dump_fp=fopen("./audio1.dump","wb");
	 assert(audio_dump_fp!=0);
}
void close_audio_dump_file(){
     fclose(audio_dump_fp);
}
void write_audio_dump_file(unsigned char *p, int size){
    fwrite(p,size,1,audio_dump_fp);
}*/

const int dsp_drop_len_host = 2000;  // 250 ms @ 8 kHz

// Host DSP jitter buffer: prebuffer (50 ms) + gentle ±1.5% clock-drift tracking
// around 90 ms target (matching beeper) + exponential fade-out on drain.
static constexpr int    kDspPrebufferSamples = 400;  // 50 ms @ 8 kHz
static constexpr int    kDspTargetSamples    = 720;  // 90 ms @ 8 kHz
static constexpr double kDspMaxDriftAdjust   = 0.015;

// Linear resampler state for DSP -> output
static double g_dsp_phase = 0.0;  // in [0,1)
static float  g_dsp_s0 = 0.0f;    // last DSP sample
static float  g_dsp_s1 = 0.0f;    // next DSP sample (lookahead)
static bool   g_dsp_buffering = true;
static int    g_dsp_idle_cbs = 0;
static std::atomic<int> g_dsp_pushed_since_cb{0};
static std::atomic<int> g_debug_dsp_dropped_since_cb{0};
static double g_dsp_rate_scale = 1.0;

static const double g_dsp_ratio = (double)DSP_AUDIO_HZ / (double)BEEPER_AUDIO_HZ;

static inline Sint16 clamp_s16(int x) {
    if (x > 32767) return 32767;
    if (x < -32768) return -32768;
    return (Sint16)x;
}

void sound_push_dsp_samples(const int16_t* samples, int count) {
    if (count <= 0) return;

    if (enable_debug_dsp && sound_stream_dsp_host.empty()) {
        std::printf("[audio] host dsp queue drained\n");
    }
    int pushed = 0;
    int debug_dsp_dropped = 0;
    for (int i = 0; i < count; ++i) {
        if (!sound_stream_dsp_host.push(samples[i], dsp_drop_len_host)) {
            debug_dsp_dropped += (count - i);
            break;
        }
        ++pushed;
    }
    g_dsp_pushed_since_cb.fetch_add(pushed, std::memory_order_relaxed);
    if (enable_debug_dsp) {
        g_debug_dsp_dropped_since_cb.fetch_add(debug_dsp_dropped, std::memory_order_relaxed);
    }
}

// Single audio mixing callback: pulls beeper (44100 Hz) and DSP (8 kHz), resamples DSP, mixes, clamps.
static void SDLCALL audio_mix_cb(void* userdata, Uint8* stream, int len_bytes) {
    // We open the device as AUDIO_S16SYS mono
    Sint16* out = (Sint16*)stream;
    const int frames = len_bytes / (int)sizeof(Sint16);

    // Clear output
    SDL_memset(stream, 0, len_bytes);
    static int last_beeper_sample=0;

    // Update adaptive DSP resample scale once per callback based on host queue level.
    const int q = (int)sound_stream_dsp_host.size();
    const int pushed = g_dsp_pushed_since_cb.exchange(0, std::memory_order_relaxed);
    const int debug_dsp_dropped = g_debug_dsp_dropped_since_cb.exchange(0, std::memory_order_relaxed);
    if (pushed > 0) {
        g_dsp_idle_cbs = 0;
    } else if (g_dsp_idle_cbs < 100) {
        ++g_dsp_idle_cbs;
    }
    const bool producer_active = (pushed > 0 || g_dsp_idle_cbs < 2);

    if (g_dsp_buffering) {
        if (q >= kDspPrebufferSamples || (q > 0 && !producer_active)) {
            g_dsp_buffering = false;
            g_dsp_rate_scale = 1.0;
        }
    } else {
        double target_scale = 1.0;
        if (producer_active) {
            double err = (double)(q - kDspTargetSamples) / (double)kDspTargetSamples;
            target_scale = 1.0 + std::max(-kDspMaxDriftAdjust, std::min(kDspMaxDriftAdjust, err * kDspMaxDriftAdjust));
        }
        g_dsp_rate_scale += (target_scale - g_dsp_rate_scale) * 0.2;
    }

    const double dsp_ratio_adjusted = g_dsp_ratio * g_dsp_rate_scale;

    for (int i = 0; i < frames; ++i) {
        // 1) Beeper @ output rate (44100 Hz)
        int beeper_sample = 0;
		if(enable_beeper){
			signed short s;
			if (sound_stream_beeper.pop(s)) {
				beeper_sample = s;
				last_beeper_sample=beeper_sample;
			}else{
				beeper_sample=last_beeper_sample;
			}
			beeper_sample=filter_beeper(beeper_sample);
		}

        // 2) DSP resample 8000 -> 44100 using linear interpolation with phase in [0,1)
        float dsp_f = 0.0f;
        if (!g_dsp_buffering) {
            g_dsp_phase += dsp_ratio_adjusted;
            while (g_dsp_phase >= 1.0) {
                g_dsp_phase -= 1.0;
                g_dsp_s0 = g_dsp_s1;
                signed short dsp_s;
                if (sound_stream_dsp_host.pop(dsp_s)) {
                    g_dsp_s1 = (float)dsp_s;
                } else {
                    // Exponential decay to zero on drain to avoid hard-step clicks
                    g_dsp_s1 *= 0.92f;
                    if (std::fabs(g_dsp_s0) < 1.0f && std::fabs(g_dsp_s1) < 1.0f) {
                        g_dsp_s0 = 0.0f;
                        g_dsp_s1 = 0.0f;
                        g_dsp_phase = 0.0;
                        g_dsp_buffering = true;
                        g_dsp_rate_scale = 1.0;
                        break;
                    }
                }
            }
            if (!g_dsp_buffering) {
                dsp_f = g_dsp_s0 + (g_dsp_s1 - g_dsp_s0) * (float)g_dsp_phase;
            }
        }

        // 3) Mix and clamp (you can add per-stream gains here if needed)
        int mixed = (int)(beeper_sample * beeper_volume + dsp_f * speaker_volume);
        out[i] = clamp_s16(mixed);
    }

    if (enable_debug_dsp) {
        static int debug_dsp_cbs = 0;
        static int debug_dsp_pushed_sum = 0;
        static int debug_dsp_dropped_sum = 0;
        debug_dsp_pushed_sum += pushed;
        debug_dsp_dropped_sum += debug_dsp_dropped;
        if (++debug_dsp_cbs >= 10) {
            if (debug_dsp_pushed_sum > 0 || debug_dsp_dropped_sum > 0 || q > 0) {
                double elapsed_s = (debug_dsp_cbs * frames) / (double)BEEPER_AUDIO_HZ;
                std::printf("[audio] q=%d in=%.0fHz drop=%d scale=%.3f (out=%.0fHz) spd=%.2f oc=%.2f\n",
                            q, (debug_dsp_pushed_sum + debug_dsp_dropped_sum) / elapsed_s,
                            debug_dsp_dropped_sum, g_dsp_rate_scale,
                            DSP_AUDIO_HZ * g_dsp_rate_scale, speed_multiplier, oc_factor);
            }
            debug_dsp_cbs = 0;
            debug_dsp_pushed_sum = 0;
            debug_dsp_dropped_sum = 0;
        }
    }
}

// Initialize one device with a callback, no SDL_mixer required.
void init_audio() {
    SDL_AudioSpec desired_spec = {};
    desired_spec.freq = (int)BEEPER_AUDIO_HZ;   // Pick beeper rate to avoid resampling it
    desired_spec.format = AUDIO_S16SYS;
    desired_spec.channels = 1;                  // mono
    desired_spec.samples = 1024;
    desired_spec.callback = audio_mix_cb;
    desired_spec.userdata = nullptr;

    // Reset DSP resampler state
    g_dsp_phase = 0.0;
    g_dsp_s0 = 0.0f;
    g_dsp_s1 = 0.0f;
    g_dsp_buffering = true;
    g_dsp_idle_cbs = 0;
    g_dsp_pushed_since_cb.store(0, std::memory_order_relaxed);
    g_debug_dsp_dropped_since_cb.store(0, std::memory_order_relaxed);
    g_dsp_rate_scale = 1.0;

    if(g_audio_device){
        //if previous audio device is not correctly shutdhown.
        //only possible for emscripten version, because variables are kept across runs
        printf("re-used audio device from last run\n");
    } else {
        g_audio_device = SDL_OpenAudioDevice(nullptr, 0, &desired_spec, nullptr, 0);
    }
    if (!g_audio_device) {
        std::printf("SDL_OpenAudioDevice failed: %s\n", SDL_GetError());
        return;
    }

    SDL_PauseAudioDevice(g_audio_device, 0);

    if (enable_mic && !g_capture_device) {
        SDL_AudioSpec want = {};
        want.freq = 7200; // Matches NC1020tw TimerB ADC rate (3.6864 MHz / 512)
        want.format = AUDIO_S16SYS;
        want.channels = 1;
        want.samples = 256;
        want.callback = mic_capture_cb;
        want.userdata = nullptr;
        g_capture_device = SDL_OpenAudioDevice(nullptr, 1, &want, nullptr, 0);
        if (!g_capture_device) {
            std::printf("[mic] SDL_OpenAudioDevice(capture) failed: %s\n", SDL_GetError());
        } else {
            SDL_PauseAudioDevice(g_capture_device, 0);
        }
    }
}

// Call on shutdown
void shutdown_audio() {
    if (g_capture_device) {
        SDL_CloseAudioDevice(g_capture_device);
        g_capture_device = 0;
        g_mic_queue.clear();
    }
    if (g_audio_device) {
        SDL_CloseAudioDevice(g_audio_device);
        g_audio_device = 0;
    }
}

static void SDLCALL mic_capture_cb(void* userdata, Uint8* stream, int len) {
    (void)userdata;
    const int16_t* in = reinterpret_cast<const int16_t*>(stream);
    const int frames = len / (int)sizeof(int16_t);
    for (int i = 0; i < frames; ++i) {
        if (g_mic_queue.size() >= 2048) {
            g_mic_queue.pop_front();
        }
        g_mic_queue.push_back(in[i]);
    }
}

uint16_t mic_read_sample() {
    if (!g_capture_device) return 0x8000;
    static uint64_t last_empty_tick = 0;
    if (last_empty_tick && SDL_GetTicks64() - last_empty_tick < 2) return 0x8000;
    int16_t raw = 0;
    bool has_sample = false;
    SDL_LockAudioDevice(g_capture_device);
    if (!g_mic_queue.empty()) {
        raw = g_mic_queue.front();
        g_mic_queue.pop_front();
        has_sample = true;
    }
    SDL_UnlockAudioDevice(g_capture_device);
    if (!has_sample) {
        last_empty_tick = SDL_GetTicks64();
        return 0x8000;
    }
    last_empty_tick = 0;

    // Software MIC preamp + ALC (mimics SPDC1024 analog preamp/ALC when ADCFFC.AGCE is enabled):
    // up to 16x gain so normal speech crosses NC1020tw VOX (< $6F),
    // with fast-attack / slow-release peak tracking to avoid clipping loud sounds.
    constexpr float kTargetPeak = 80.0f * 256.0f; // target ~±80 in 8-bit ADC space
    constexpr float kMinEnv     = 1280.0f;        // caps max gain at 16x
    const bool agc_en = (nc2k_states.ext_reg[0x2b] & 0x01) != 0; // AGCE read-back 1 = enabled
    float gain = 1.0f;
    if (agc_en) {
        float abs_in = (float)(raw < 0 ? -(int)raw : (int)raw);
        if (abs_in > g_mic_env) {
            g_mic_env = abs_in;
        } else {
            g_mic_env = g_mic_env * 0.9995f + abs_in * 0.0005f;
            if (g_mic_env < kMinEnv) g_mic_env = kMinEnv;
        }
        gain = kTargetPeak / g_mic_env;
    }
    int v = 32768 + (int)(raw * gain);
    if (v < 0) v = 0;
    if (v > 65535) v = 65535;
    return (uint16_t)v;
}

