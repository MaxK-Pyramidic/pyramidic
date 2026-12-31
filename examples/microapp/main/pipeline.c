/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
#include "pipeline.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "aac_decoder.h"
#include "audio_sonic.h"
#include "board_pins_config.h"
#include "esp_flash.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "opus_decoder.h"
#include "pcm5102_i2s_stream.h"
#include "ringbuf.h"
#include "sdkconfig.h"
#include "pyramidic_bench.h"
#include "pyramidic_element.h"

static const char *TAG = "MICROAPP_PIPE";

/* Rationale: the app's stable task priorities on the classic ESP32. On the
 * single-core S2 the USB-CDC console needs headroom, so the element
 * priorities are lowered to 1. The sink stays below the producer tasks. */
static int source_prio(void)
{
#if defined(CONFIG_IDF_TARGET_ESP32S2)
    return 1;
#else
    return 4;
#endif
}

static int decoder_prio(void)
{
#if defined(CONFIG_IDF_TARGET_ESP32S2)
    return 1;
#else
    return configMAX_PRIORITIES - 1;
#endif
}

static int element_prio(void)
{
#if defined(CONFIG_IDF_TARGET_ESP32S2)
    return 1;
#else
    return configMAX_PRIORITIES - 1;
#endif
}

static int sink_prio(void)
{
#if defined(CONFIG_IDF_TARGET_ESP32S2)
    return 1;
#else
    return configMAX_PRIORITIES - 2;
#endif
}

/* Rationale: both codecs default to the shipped rings 4K/8K/8K (Kconfig and
 * sdkconfig.defaults); the codec split stays so one side can be overridden
 * without touching the other. AAC's smaller frames and lighter decode path
 * are why 4K/8K/8K was first safe there — the freed memory leaves room for
 * the element's initial output page allocation at AAC stereo 44.1/88.2/96k.
 * Same three call sites for both codecs; only the selected Kconfig values
 * differ.
 * Every target resolves 4/8/8 from the base defaults except ESP32-S2, which
 * overrides to 1024/4096/2048 in sdkconfig.defaults.esp32s2. */
static int source_out_rb(microapp_codec_t codec)
{
    return codec == MICROAPP_CODEC_AAC ? CONFIG_MICROAPP_AAC_SOURCE_OUT_RB
                                       : CONFIG_MICROAPP_SOURCE_OUT_RB;
}

static int decoder_out_rb(microapp_codec_t codec)
{
    return codec == MICROAPP_CODEC_AAC ? CONFIG_MICROAPP_AAC_DECODER_OUT_RB
                                       : CONFIG_MICROAPP_DECODER_OUT_RB;
}

static int element_out_rb(microapp_codec_t codec)
{
    return codec == MICROAPP_CODEC_AAC ? CONFIG_MICROAPP_AAC_ELEMENT_OUT_RB
                                       : CONFIG_MICROAPP_ELEMENT_OUT_RB;
}

microapp_ring_sizes_t microapp_pipeline_ring_sizes(microapp_codec_t codec)
{
    microapp_ring_sizes_t sizes = {
        .source = source_out_rb(codec),
        .decoder = decoder_out_rb(codec),
        .element = element_out_rb(codec),
    };
    return sizes;
}

const char *microapp_element_name(microapp_element_t element)
{
    /* Pipeline tag: our element is "pyramidic"; the ADF reference element
       keeps its vendor tag "audio_sonic". */
    return element == MICROAPP_ELEMENT_PYRAMIDIC ? "pyramidic" : "audio_sonic";
}

static esp_err_t build_source(microapp_pipeline_t *p,
                              const microapp_flavour_t *flavour)
{
    embed_flash_stream_cfg_t cfg = EMBED_FLASH_STREAM_CFG_DEFAULT();
    cfg.out_rb_size = source_out_rb(p->codec);
    cfg.buf_sz = 4096;
    cfg.task_prio = source_prio();
    cfg.task_core = 0;
    cfg.extern_stack = false;
    p->source = embed_flash_stream_init(&cfg);
    if (p->source == NULL) {
        return ESP_ERR_NO_MEM;
    }

    p->embed_info.address = flavour->data;
    p->embed_info.size = (int)flavour->size;
    esp_err_t err = embed_flash_stream_set_context(p->source, &p->embed_info, 1);
    if (err != ESP_OK) {
        return err;
    }
    audio_element_set_uri(p->source, flavour->uri);
    return ESP_OK;
}

static esp_err_t build_decoder(microapp_pipeline_t *p)
{
    if (p->codec == MICROAPP_CODEC_OPUS) {
        opus_decoder_cfg_t cfg = DEFAULT_OPUS_DECODER_CONFIG();
        cfg.out_rb_size = decoder_out_rb(p->codec);
        cfg.task_stack = 32 * 1024;
        cfg.task_prio = decoder_prio();
        cfg.task_core = 0;
        cfg.stack_in_ext = false;
        p->decoder = decoder_opus_init(&cfg);
    } else {
        aac_decoder_cfg_t cfg = DEFAULT_AAC_DECODER_CONFIG();
        cfg.out_rb_size = decoder_out_rb(p->codec);
        cfg.task_prio = decoder_prio();
        cfg.task_core = 0;
        cfg.stack_in_ext = false;
        p->decoder = aac_decoder_init(&cfg);
    }
    return p->decoder != NULL ? ESP_OK : ESP_ERR_NO_MEM;
}

static esp_err_t build_element(microapp_pipeline_t *p, float speed)
{
    if (p->element_kind == MICROAPP_ELEMENT_PYRAMIDIC) {
        pyramidic_element_cfg_t cfg = DEFAULT_PYRAMIDIC_ELEMENT_CONFIG();
        cfg.sample_rate = p->dsp_rate;
        cfg.channels = p->channels;
        cfg.speed = speed;
        cfg.pitch = 1.0f;
        cfg.task_core = 0;
        cfg.task_prio = element_prio();
        cfg.out_rb_size = element_out_rb(p->codec);
        cfg.task_stack = PYRAMIDIC_ELEMENT_TASK_STACK;
        cfg.stack_in_ext = false;
        /* Rationale: the direct feed reads this ring, so
           its size is the ceiling term for the core input autogrowth. */
        cfg.feed_ring_bytes = decoder_out_rb(p->codec);
        p->element = pyramidic_element_init(&cfg);
        if (p->element == NULL) {
            return ESP_ERR_NO_MEM;
        }
        esp_err_t err = pyramidic_element_set_info(p->element, p->dsp_rate,
                                               p->channels);
        if (err != ESP_OK) {
            return err;
        }
        return pyramidic_element_set_pitch_and_speed_info(p->element, 1.0f, speed);
    }

    sonic_cfg_t cfg = DEFAULT_SONIC_CONFIG();
    cfg.sonic_info.samplerate = p->dsp_rate;
    cfg.sonic_info.channel = p->channels;
    cfg.sonic_info.pitch = 1.0f;
    cfg.sonic_info.speed = speed;
    cfg.sonic_info.resample_linear_interpolate = 0;
    cfg.out_rb_size = element_out_rb(p->codec);
    cfg.task_core = 0;
    cfg.task_prio = element_prio();
    cfg.task_stack = SONIC_TASK_STACK;
    cfg.stack_in_ext = false;
    p->element = sonic_init(&cfg);
    if (p->element == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = sonic_set_info(p->element, p->dsp_rate, p->channels);
    if (err != ESP_OK) {
        return err;
    }
    return sonic_set_pitch_and_speed_info(p->element, 1.0f, speed);
}

static esp_err_t build_sink(microapp_pipeline_t *p)
{
    /* Rationale: a PCM5102A I2S sink is the app's real-time clock. It runs
     * with no DAC attached (XSMT defaults to GPIO 13; -1 opts out), and its
     * slot mode must match the stream: a stereo-clocked drain cannot be paced
     * by a mono feed, so mono keeps a mono clock and real backpressure. */
    board_i2s_pin_t pins = {0};
    esp_err_t err = get_i2s_pins(0, &pins);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "board pin map failed: %s", esp_err_to_name(err));
        return err;
    }

    pcm5102_i2s_stream_cfg_t cfg = PCM5102_I2S_STREAM_CFG_DEFAULT();
    cfg.bclk_pin = (gpio_num_t)pins.bck_io_num;
    cfg.lrck_pin = (gpio_num_t)pins.ws_io_num;
    cfg.dout_pin = (gpio_num_t)pins.data_out_num;
    cfg.sample_rate = p->dsp_rate;
    cfg.channels = p->channels;
    cfg.buffer_len = 8192;
    cfg.task_prio = sink_prio();
    cfg.task_core = 0;
    cfg.stack_in_ext = false;
    cfg.xsmt_pin = CONFIG_MICROAPP_PCM5102_XSMT_GPIO >= 0
                       ? (gpio_num_t)CONFIG_MICROAPP_PCM5102_XSMT_GPIO
                       : GPIO_NUM_NC;
    p->sink = pcm5102_i2s_stream_init(&cfg);
    if (p->sink == NULL) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG,
             "sink clock: pcm5102a %s BCLK %dHz on pins %d/%d/%d (paces at 1x, XSMT %d)",
             p->channels == 1 ? "mono" : "stereo", p->dsp_rate, cfg.bclk_pin,
             cfg.lrck_pin, cfg.dout_pin, cfg.xsmt_pin);
    return ESP_OK;
}

esp_err_t microapp_pipeline_build(microapp_pipeline_t *p,
                                  const microapp_flavour_t *flavour,
                                  microapp_element_t element, float speed)
{
    memset(p, 0, sizeof(*p));
    p->element_kind = element;
    p->codec = flavour->codec;
    p->dsp_rate = flavour->dsp_rate;
    /* Rationale: the DSP stream is created with this count at open and cannot
     * change it later — it must be the asset's true decoded count, stated in
     * the flavour table and verified against music-info at run time. */
    p->channels = flavour->decoded_channels > 0 ? flavour->decoded_channels : 2;
    p->nominal_rate = flavour->nominal_rate;
    p->input_seconds = flavour->input_seconds;

    audio_pipeline_cfg_t pipeline_cfg = DEFAULT_AUDIO_PIPELINE_CONFIG();
#if !defined(CONFIG_IDF_TARGET_ESP32S2)
    pipeline_cfg.rb_size = 16 * 1024;
#endif
    p->pipeline = audio_pipeline_init(&pipeline_cfg);
    if (p->pipeline == NULL) {
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = build_source(p, flavour);
    if (err == ESP_OK) {
        err = build_decoder(p);
    }
    if (err == ESP_OK) {
        err = build_element(p, speed);
    }
    if (err == ESP_OK) {
        err = build_sink(p);
    }
    if (err != ESP_OK) {
        microapp_pipeline_stop_destroy(p);
        return err;
    }

    audio_pipeline_register(p->pipeline, p->source, "source");
    audio_pipeline_register(p->pipeline, p->decoder, "decoder");
    audio_pipeline_register(p->pipeline, p->element,
                            microapp_element_name(p->element_kind));
    audio_pipeline_register(p->pipeline, p->sink, "sink");

    const char *link_tags[] = {"source", "decoder",
                               microapp_element_name(p->element_kind), "sink"};
    err = audio_pipeline_link(p->pipeline, link_tags, 4);
    if (err != ESP_OK) {
        microapp_pipeline_stop_destroy(p);
        return err;
    }
    return ESP_OK;
}

esp_err_t microapp_pipeline_start(microapp_pipeline_t *p)
{
    audio_event_iface_cfg_t evt_cfg = AUDIO_EVENT_IFACE_DEFAULT_CFG();
    p->events = audio_event_iface_init(&evt_cfg);
    if (p->events == NULL) {
        return ESP_ERR_NO_MEM;
    }
    audio_pipeline_set_listener(p->pipeline, p->events);

    esp_err_t err = audio_pipeline_run(p->pipeline);
    if (err != ESP_OK) {
        return err;
    }

    pyramidic_bench_topology_t topology;
    if (pyramidic_bench_discover_topology(p->pipeline, &topology) !=
        PYRAMIDIC_BENCH_OK) {
        return ESP_FAIL;
    }
    pyramidic_bench_log_topology(&topology);
    if (!pyramidic_bench_topology_is_wired(&topology)) {
        ESP_LOGE(TAG, "pipeline topology is not wired");
        return ESP_FAIL;
    }
    /* Rationale: the bench line above is wiring truth (sizes/shared). This
     * companion line is the user's map: what plays, through what, into what,
     * in plain words. */
    ESP_LOGI(TAG, "pipeline: embed-flash -> %s -> %s -> pcm5102a (no DAC required) | buffers %u/%u/%u bytes, shared %d/%d/%d",
             p->codec == MICROAPP_CODEC_OPUS ? "opus-decoder" : "aac-decoder",
             microapp_element_name(p->element_kind),
             (unsigned)topology.source_decoder_size,
             (unsigned)topology.decoder_element_size,
             (unsigned)topology.element_sink_size,
             topology.source_decoder_shared ? 1 : 0,
             topology.decoder_element_shared ? 1 : 0,
             topology.element_sink_shared ? 1 : 0);
    return ESP_OK;
}

static size_t progress_filled(audio_element_handle_t el, bool input)
{
    if (el == NULL) {
        return 0;
    }
    ringbuf_handle_t rb = input ? audio_element_get_input_ringbuf(el)
                                : audio_element_get_output_ringbuf(el);
    return rb != NULL ? rb_bytes_filled(rb) : 0;
}

/* Rationale: the end line reports the mode the initialized flash driver
 * actually uses, not the Kconfig ask. esp_flash_default_chip->read_mode is
 * public and set by esp_flash_init (Kconfig default, corrected only by
 * auto-detect); the bootloader banner (SPI Mode: ...) remains the boot-time
 * cross-check. There is no public getter for the cache's live mode; reading
 * SPI cache registers is per-target and out of scope here. Frequency has no
 * public runtime getter either, so it is labelled as the Kconfig value.
 * Uppercase matches the banner vocabulary; the machine line uses lowercase
 * Kconfig spelling. */
static esp_flash_io_mode_t runtime_flash_mode(void)
{
    esp_flash_t *chip = esp_flash_default_chip;
    return chip != NULL ? chip->read_mode : SPI_FLASH_READ_MODE_MAX;
}

const char *microapp_flash_mode_name(void)
{
    switch (runtime_flash_mode()) {
    case SPI_FLASH_QIO:
        return "QIO";
    case SPI_FLASH_QOUT:
        return "QOUT";
    case SPI_FLASH_DIO:
        return "DIO";
    case SPI_FLASH_DOUT:
        return "DOUT";
    case SPI_FLASH_FASTRD:
        return "FASTRD";
    case SPI_FLASH_SLOWRD:
        return "SLOWRD";
    case SPI_FLASH_OPI_STR:
        return "OPI_STR";
    case SPI_FLASH_OPI_DTR:
        return "OPI_DTR";
    default:
        return "?";
    }
}

const char *microapp_flash_mode_id(void)
{
    switch (runtime_flash_mode()) {
    case SPI_FLASH_QIO:
        return "qio";
    case SPI_FLASH_QOUT:
        return "qout";
    case SPI_FLASH_DIO:
        return "dio";
    case SPI_FLASH_DOUT:
        return "dout";
    case SPI_FLASH_FASTRD:
        return "fastrd";
    case SPI_FLASH_SLOWRD:
        return "slowrd";
    case SPI_FLASH_OPI_STR:
        return "opi_str";
    case SPI_FLASH_OPI_DTR:
        return "opi_dtr";
    default:
        return "?";
    }
}

const char *microapp_flash_freq_name(void)
{
#if defined(CONFIG_ESPTOOLPY_FLASHFREQ_80M)
    return "80MHz";
#elif defined(CONFIG_ESPTOOLPY_FLASHFREQ_40M)
    return "40MHz";
#elif defined(CONFIG_ESPTOOLPY_FLASHFREQ_60M)
    return "60MHz";
#elif defined(CONFIG_ESPTOOLPY_FLASHFREQ_48M)
    return "48MHz";
#elif defined(CONFIG_ESPTOOLPY_FLASHFREQ_30M)
    return "30MHz";
#elif defined(CONFIG_ESPTOOLPY_FLASHFREQ_26M)
    return "26MHz";
#elif defined(CONFIG_ESPTOOLPY_FLASHFREQ_24M)
    return "24MHz";
#elif defined(CONFIG_ESPTOOLPY_FLASHFREQ_20M)
    return "20MHz";
#elif defined(CONFIG_ESPTOOLPY_FLASHFREQ_16M)
    return "16MHz";
#elif defined(CONFIG_ESPTOOLPY_FLASHFREQ_120M)
    return "120MHz";
#else
    return "?";
#endif
}

int microapp_flash_freq_mhz(void)
{
#if defined(CONFIG_ESPTOOLPY_FLASHFREQ_80M)
    return 80;
#elif defined(CONFIG_ESPTOOLPY_FLASHFREQ_40M)
    return 40;
#elif defined(CONFIG_ESPTOOLPY_FLASHFREQ_60M)
    return 60;
#elif defined(CONFIG_ESPTOOLPY_FLASHFREQ_48M)
    return 48;
#elif defined(CONFIG_ESPTOOLPY_FLASHFREQ_30M)
    return 30;
#elif defined(CONFIG_ESPTOOLPY_FLASHFREQ_26M)
    return 26;
#elif defined(CONFIG_ESPTOOLPY_FLASHFREQ_24M)
    return 24;
#elif defined(CONFIG_ESPTOOLPY_FLASHFREQ_20M)
    return 20;
#elif defined(CONFIG_ESPTOOLPY_FLASHFREQ_16M)
    return 16;
#elif defined(CONFIG_ESPTOOLPY_FLASHFREQ_120M)
    return 120;
#else
    return 0;
#endif
}

const char *microapp_element_tag(microapp_element_t element)
{
    /* Rationale: the A/B side must read at a glance — Pyramidic vs ADF
     * audio_sonic, OPUS vs AAC. Front position carries the highlight; no
     * ANSI needed. */
    return element == MICROAPP_ELEMENT_PYRAMIDIC ? "Pyramidic" : "ADF audio_sonic";
}

const char *microapp_codec_tag(microapp_codec_t codec)
{
    return codec == MICROAPP_CODEC_OPUS ? "OPUS" : "AAC";
}

static const char *channels_word(int channels)
{
    return channels == 1 ? "MONO" : "STEREO";
}

static void heartbeat_print(const char *element, const char *codec,
                            float played_s, float total_s, int rate,
                            const char *ch_word, const char *path,
                            float target, float cur_rtf,
                            float b0_f, unsigned b0_t, float b1_f,
                            unsigned b1_t, float b2_f, unsigned b2_t,
                            uint32_t hp_kb, uint64_t fpos, int fsize)
{
    /* Rationale: the beat goes through raw printf with no green log prefix,
     * so it stands out as plain lines in a green INFO stream. Two lines,
     * dynamic story first (progress, asked/got), static context second;
     * element+codec ride line 1 so the A/B side is visible without
     * scrolling. printf stays (distinction-by-absence). */
    if (total_s > 0.0f) {
        printf("BEAT: %s %s %.1f/%.1fs PCM:%dK %s %s ASKED:%.2fx GOT:%.2fx\n",
               element, codec, played_s, total_s, rate / 1000, ch_word,
               path, target, cur_rtf);
    } else {
        printf("BEAT: %s %s %.1fs PCM:%dK %s %s ASKED:%.2fx GOT:%.2fx\n",
               element, codec, played_s, rate / 1000, ch_word, path,
               target, cur_rtf);
    }
    int fpos_pct = fsize > 0 ? (int)((fpos * 100u) / (uint64_t)fsize) : 0;
    if (fpos_pct > 100) {
        fpos_pct = 100;
    }
    printf("BEAT: CPU:%dMHz FLASH:%s %s BUF:%.1f/%uK %.1f/%uK %.1f/%uK "
           "FPOS:%" PRIu64 "/%d(%d%%) HEAP:%" PRIu32 "K\n",
            CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ, microapp_flash_freq_name(),
            microapp_flash_mode_name(), b0_f, b0_t, b1_f, b1_t, b2_f, b2_t, fpos,
            fsize, fpos_pct, hp_kb);
}

void microapp_pipeline_log_progress(microapp_pipeline_t *p, float target,
                                    float cur_rtf, uint32_t sink_max,
                                    uint32_t sink_start)
{
    int live_rate = (p->music_info_seen && p->decoded_rate > 0)
                        ? p->decoded_rate
                        : p->dsp_rate;
    int live_ch = (p->music_info_seen && p->decoded_channels > 0)
                      ? p->decoded_channels
                      : p->channels;
    int bps = live_rate > 0 && live_ch > 0 ? live_rate * live_ch * 2 : 0;
    float played_s = bps > 0 ? (float)sink_max / (float)bps : 0.0f;
    /* Total output at target from the staged input length — the app cannot
     * see the future, but the asset length is stable per staged file. */
    float total_s = 0.0f;
    if (p->input_seconds > 0.0f && p->nominal_rate > 0 && target > 0.0f &&
        p->dsp_rate > 0) {
        total_s = p->input_seconds * (float)p->nominal_rate / target /
                  (float)p->dsp_rate;
    }
    (void)sink_start;

    pyramidic_bench_topology_t topo;
    size_t b0_f = 0, b0_t = 0, b1_f = 0, b1_t = 0, b2_f = 0, b2_t = 0;
    if (pyramidic_bench_discover_topology(p->pipeline, &topo) == PYRAMIDIC_BENCH_OK) {
        b0_t = topo.source_decoder_size;
        b1_t = topo.decoder_element_size;
        b2_t = topo.element_sink_size;
        b0_f = progress_filled(p->decoder, true);
        b1_f = progress_filled(p->element, true);
        b2_f = progress_filled(p->sink, true);
    }
    uint32_t hp_kb = (uint32_t)(esp_get_free_heap_size() / 1024u);

    /* Rationale: FPOS is the source element's decoded-input progress — the
     * only coordinate that says how far the asset actually reached when a
     * short run ends (sink bytes can lag or lead under backpressure). */
    uint64_t fpos = 0;
    if (p->source != NULL) {
        audio_element_info_t info = {0};
        if (audio_element_getinfo(p->source, &info) == ESP_OK) {
            fpos = info.byte_pos;
        }
    }

    heartbeat_print(microapp_element_tag(p->element_kind),
                    microapp_codec_tag(p->codec),
                    played_s, total_s, live_rate, channels_word(live_ch),
                    microapp_path_id(live_rate), target, cur_rtf,
                    (float)b0_f / 1024.0f, (unsigned)(b0_t / 1024u),
                    (float)b1_f / 1024.0f, (unsigned)(b1_t / 1024u),
                    (float)b2_f / 1024.0f, (unsigned)(b2_t / 1024u), hp_kb,
                    fpos, p->embed_info.size);
}

void microapp_pipeline_pump(microapp_pipeline_t *p)
{
    if (p->events == NULL) {
        return;
    }
    audio_event_iface_msg_t msg;
    while (audio_event_iface_listen(p->events, &msg, 0) == ESP_OK) {
        if (msg.source_type != AUDIO_ELEMENT_TYPE_ELEMENT) {
            continue;
        }
        if (msg.cmd == AEL_MSG_CMD_REPORT_MUSIC_INFO &&
            (audio_element_handle_t)msg.source == p->decoder) {
            audio_element_info_t info = {0};
            if (audio_element_getinfo(p->decoder, &info) == ESP_OK) {
                p->decoded_rate = info.sample_rates;
                p->decoded_channels = info.channels;
                p->decoded_bits = info.bits;
                p->music_info_seen = true;
                ESP_LOGI(TAG, "decoder info: rate=%d ch=%d bits=%d",
                         p->decoded_rate, p->decoded_channels,
                         p->decoded_bits);
                if (p->decoded_channels != p->channels) {
                    ESP_LOGW(TAG,
                             "channel mismatch: asset decodes to %dch but "
                             "the DSP runs %dch — fix the flavour table",
                             p->decoded_channels, p->channels);
                }
            }
        } else if (msg.cmd == AEL_MSG_CMD_REPORT_STATUS) {
            intptr_t status = (intptr_t)msg.data;
            if (status == AEL_STATUS_ERROR_OPEN ||
                status == AEL_STATUS_ERROR_PROCESS ||
                status == AEL_STATUS_ERROR_OUTPUT ||
                status == AEL_STATUS_ERROR_INPUT) {
                ESP_LOGE(TAG, "element error status=%d", (int)status);
                p->element_error = true;
            }
        }
    }
}

void microapp_pipeline_stop_destroy(microapp_pipeline_t *p)
{
    if (p->pipeline != NULL) {
        audio_pipeline_stop(p->pipeline);
        audio_pipeline_wait_for_stop(p->pipeline);
        audio_pipeline_terminate(p->pipeline);
    }
    if (p->pipeline != NULL && p->events != NULL) {
        audio_pipeline_remove_listener(p->pipeline);
    }
    if (p->events != NULL) {
        audio_event_iface_destroy(p->events);
        p->events = NULL;
    }
    if (p->pipeline != NULL) {
        if (p->source != NULL) {
            audio_pipeline_unregister(p->pipeline, p->source);
        }
        if (p->decoder != NULL) {
            audio_pipeline_unregister(p->pipeline, p->decoder);
        }
        if (p->element != NULL) {
            audio_pipeline_unregister(p->pipeline, p->element);
        }
        if (p->sink != NULL) {
            audio_pipeline_unregister(p->pipeline, p->sink);
        }
        audio_pipeline_deinit(p->pipeline);
        p->pipeline = NULL;
    }
    if (p->source != NULL) {
        audio_element_deinit(p->source);
        p->source = NULL;
    }
    if (p->decoder != NULL) {
        audio_element_deinit(p->decoder);
        p->decoder = NULL;
    }
    if (p->element != NULL) {
        audio_element_deinit(p->element);
        p->element = NULL;
    }
    if (p->sink != NULL) {
        audio_element_deinit(p->sink);
        p->sink = NULL;
    }
    /* Rationale: vTaskDelete'd element tasks are reaped (TCB + stack freed)
     * by the idle task, not at audio_element_deinit. Without a yield the next
     * build samples the heap before the reaping and reads a ~44K "leak"
     * (measured: 4 stacks, 44,368 B, audio_element_run). The settle
     * runs between runs only; the in-run RTF window is untouched. */
    vTaskDelay(pdMS_TO_TICKS(20));
}
