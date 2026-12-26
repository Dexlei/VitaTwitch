/*
 * HLS player: hardware H.264 (sceAvcdec) + hardware AAC (sceAudiodec).
 *
 *  hls thread -> video queue -> decode thread (core 1): sceAvcdecDecode -> ring of RGBA textures
 *                                                  -> main thread: picks the due frame, vita2d
 *             -> audio queue -> audio thread (core 2): sceAudiodecDecode -> sceAudioOut
 *
 * The audio thread drives the master clock; frames are presented when the
 * clock reaches their pts (late ones are dropped, early ones wait in the ring).
 * The decoders are used directly: the system SceAvPlayer cannot open HLS URLs
 * (NetStream ships a modified WebMAF build of it, not usable here).
 */
#include "player.h"
#include "adts.h"
#include "chat.h"
#include "chat_view.h"
#include "hls.h"
#include "images.h"
#include "log.h"
#include "pktqueue.h"
#include "ts_demux.h"
#include "ui.h"

#include <malloc.h>
#include <stdio.h>
#include <string.h>

#include <psp2/audiodec.h>
#include <psp2/audioout.h>
#include <psp2/ctrl.h>
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/videodec.h>

#define CHAT_PANEL_W 320
#define ALIGN16(x) (((x) + 15) & ~15)
#define AUDIO_GRAIN 1024
#define PTS_PER_MS 90

/* ------------------------------------------------------------------ clock */

typedef struct {
    pthread_mutex_t lock;
    int valid;
    int64_t pts;     /* 90 kHz */
    uint64_t time;   /* sceKernelGetProcessTimeWide() when pts was set */
    int64_t cap_us;  /* max extrapolation (freezes the clock on audio stalls) */
} av_clock_t;

static void clock_set(av_clock_t *c, int64_t pts, int64_t cap_us)
{
    pthread_mutex_lock(&c->lock);
    c->pts = pts;
    c->time = sceKernelGetProcessTimeWide();
    c->cap_us = cap_us;
    c->valid = 1;
    pthread_mutex_unlock(&c->lock);
}

static int64_t clock_get(av_clock_t *c)
{
    int64_t r = TS_NOPTS;
    pthread_mutex_lock(&c->lock);
    if (c->valid) {
        int64_t el = (int64_t)(sceKernelGetProcessTimeWide() - c->time);
        if (el > c->cap_us)
            el = c->cap_us;
        r = c->pts + el * 9 / 100;
    }
    pthread_mutex_unlock(&c->lock);
    return r;
}

/* ----------------------------------------------------------------- player */

typedef struct {
    pktqueue_t vq, aq;
    hls_t hls;
    av_clock_t clock;
    int freerun;                /* no audio: clock runs on wall time */

    volatile int audio_running;
    volatile int audio_done;
    volatile int audio_buffering;
    volatile int audio_failed;
    volatile int rebuffers;     /* times audio ran dry and had to buffer again */
    SceUID audio_thread;
} player_t;

static player_t g_pl;

/* ------------------------------------------------------------ audio thread */

static int audio_thread(SceSize args, void *argp)
{
    player_t *pl = *(player_t **)argp;
    static int16_t silence[AUDIO_GRAIN * 2];
    static int16_t accum[AUDIO_GRAIN * 2 * 4];
    int accum_frames = 0;
    int64_t accum_pts = TS_NOPTS;

    int port = -1, rate = 0, chans = 0;
    int lib_init = 0, dec_ok = 0, prebuffer = 1, underflows = 0, audio_errors = 0;
    SceAudiodecCtrl ctrl;
    SceAudiodecInfo info;
    uint8_t *es = NULL;
    int16_t *pcm = NULL;

    memset(silence, 0, sizeof(silence));

    while (pl->audio_running) {
        if (prebuffer) {
            /* wait for ~1 s of audio before (re)starting output */
            if (pq_span(&pl->aq) >= 1000 * PTS_PER_MS ||
                (pl->hls.finished && pq_count(&pl->aq) > 0)) {
                prebuffer = 0;
            } else {
                pl->audio_buffering = 1;
                if (port >= 0)
                    sceAudioOutOutput(port, silence);
                else
                    sceKernelDelayThread(10000);
                continue;
            }
        }

        packet_t *p = pq_get(&pl->aq, 20);
        if (!p) {
            if (port >= 0)
                sceAudioOutOutput(port, silence);
            if (++underflows > 10 && !prebuffer) {
                prebuffer = 1;
                pl->rebuffers++;
            }
            continue;
        }
        underflows = 0;

        adts_info_t ai;
        if (adts_parse(p->data, p->size, &ai) < 0 || ai.channels > 2) {
            pkt_free(p);
            continue;
        }

        if (!dec_ok || ai.sample_rate != rate || ai.channels != chans) {
            if (dec_ok) {
                sceAudiodecDeleteDecoder(&ctrl);
                dec_ok = 0;
            }
            if (!lib_init) {
                SceAudiodecInitParam init;
                memset(&init, 0, sizeof(init));
                init.size = sizeof(init.aac);
                init.aac.totalStreams = 1;
                int ir = sceAudiodecInitLibrary(SCE_AUDIODEC_TYPE_AAC, &init);
                if (ir < 0) {
                    LOGE("audio: sceAudiodecInitLibrary 0x%08X, sigo sin sonido", (unsigned)ir);
                    pl->audio_failed = 1;
                    pkt_free(p);
                    break;
                }
                lib_init = 1;
            }
            memset(&info, 0, sizeof(info));
            info.size = sizeof(info.aac);
            info.aac.isAdts = 1;
            info.aac.ch = ai.channels;
            info.aac.samplingRate = ai.sample_rate;
            info.aac.isSbr = 0;
            memset(&ctrl, 0, sizeof(ctrl));
            ctrl.size = sizeof(ctrl);
            ctrl.wordLength = SCE_AUDIODEC_WORD_LENGTH_16BITS;
            ctrl.pInfo = &info;
            int cr = sceAudiodecCreateDecoder(&ctrl, SCE_AUDIODEC_TYPE_AAC);
            if (cr < 0) {
                LOGE("audio: sceAudiodecCreateDecoder 0x%08X (%d Hz, %d canales), sigo sin sonido",
                     (unsigned)cr, ai.sample_rate, ai.channels);
                pl->audio_failed = 1;
                pkt_free(p);
                break;
            }
            dec_ok = 1;
            free(es);
            free(pcm);
            es = memalign(SCE_AUDIODEC_ALIGNMENT_SIZE, SCE_AUDIODEC_ROUND_UP(ctrl.maxEsSize));
            pcm = memalign(SCE_AUDIODEC_ALIGNMENT_SIZE, SCE_AUDIODEC_ROUND_UP(ctrl.maxPcmSize));

            SceAudioOutMode mode = ai.channels == 1 ? SCE_AUDIO_OUT_MODE_MONO : SCE_AUDIO_OUT_MODE_STEREO;
            if (port < 0) {
                port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, AUDIO_GRAIN, ai.sample_rate, mode);
                if (port >= 0) {
                    int vol[2] = { SCE_AUDIO_VOLUME_0DB, SCE_AUDIO_VOLUME_0DB };
                    sceAudioOutSetVolume(port, SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH, vol);
                }
            } else {
                sceAudioOutSetConfig(port, AUDIO_GRAIN, ai.sample_rate, mode);
            }
            if (port < 0 || !es || !pcm) {
                LOGE("audio: no se pudo abrir la salida (puerto 0x%08X, memoria %s)", (unsigned)port,
                     es && pcm ? "ok" : "sin memoria");
                pl->audio_failed = 1;
                pkt_free(p);
                break;
            }
            LOGI("audio: AAC %d Hz, %d canales", ai.sample_rate, ai.channels);
            rate = ai.sample_rate;
            chans = ai.channels;
            accum_frames = 0;
        }

        if ((uint32_t)p->size > ctrl.maxEsSize) {
            pkt_free(p);
            continue;
        }
        memcpy(es, p->data, (size_t)p->size);
        ctrl.pEs = es;
        ctrl.pPcm = pcm;
        int r = sceAudiodecDecode(&ctrl);
        int64_t pts = p->pts;
        pkt_free(p);
        if (r < 0) {
            if (++audio_errors <= 5)
                LOGW("audio: error al decodificar AAC 0x%08X", (unsigned)r);
            sceAudiodecClearContext(&ctrl);
            continue;
        }

        int frames = (int)(ctrl.outputPcmSize / (sizeof(int16_t) * (unsigned)chans));
        int room = (int)(sizeof(accum) / sizeof(int16_t)) / chans - accum_frames;
        if (frames > room)
            frames = room;
        if (accum_frames == 0)
            accum_pts = pts;
        memcpy(accum + accum_frames * chans, pcm, (size_t)frames * chans * sizeof(int16_t));
        accum_frames += frames;

        int64_t grain_dur = (int64_t)AUDIO_GRAIN * 90000 / rate;
        while (accum_frames >= AUDIO_GRAIN && pl->audio_running) {
            sceAudioOutOutput(port, accum);
            pl->audio_buffering = 0;
            /* the previous grain is what is audible right now */
            if (accum_pts != TS_NOPTS)
                clock_set(&pl->clock, accum_pts - grain_dur, grain_dur * 100 / 9 * 2);
            accum_frames -= AUDIO_GRAIN;
            memmove(accum, accum + AUDIO_GRAIN * chans, (size_t)accum_frames * chans * sizeof(int16_t));
            if (accum_pts != TS_NOPTS)
                accum_pts += grain_dur;
        }
    }

    if (port >= 0)
        sceAudioOutReleasePort(port);
    if (dec_ok)
        sceAudiodecDeleteDecoder(&ctrl);
    if (lib_init)
        sceAudiodecTermLibrary(SCE_AUDIODEC_TYPE_AAC);
    free(es);
    free(pcm);
    pl->audio_done = 1;
    return sceKernelExitDeleteThread(0);
}

/* ---------------------------------------------------------- video decoder */

typedef struct {
    int lib_init;
    SceUID memblock;
    SceAvcdecCtrl ctrl;
    int created;
    int w, h;             /* decoder / texture size (16-aligned) */
    unsigned pitch;       /* texture pitch in pixels */
} vdec_t;

static void vdec_close(vdec_t *v)
{
    if (v->created)
        sceAvcdecDeleteDecoder(&v->ctrl);
    if (v->memblock >= 0)
        sceKernelFreeMemBlock(v->memblock);
    if (v->lib_init)
        sceVideodecTermLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC);
    memset(v, 0, sizeof(*v));
    v->memblock = -1;
}

static int vdec_open(vdec_t *v, int w, int h, char *err, int errlen)
{
    static const int refs_try[] = { 6, 4, 3 };
    int ret = -1;

    memset(v, 0, sizeof(*v));
    v->memblock = -1;
    v->w = ALIGN16(w > 0 ? w : 1280);
    v->h = ALIGN16(h > 0 ? h : 720);

    for (unsigned i = 0; i < sizeof(refs_try) / sizeof(refs_try[0]); i++) {
        SceVideodecQueryInitInfoHwAvcdec init;
        memset(&init, 0, sizeof(init));
        init.size = sizeof(init);
        init.horizontal = v->w;
        init.vertical = v->h;
        init.numOfRefFrames = refs_try[i];
        init.numOfStreams = 1;
        ret = sceVideodecInitLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC, &init);
        if (ret < 0)
            continue;
        v->lib_init = 1;

        SceAvcdecQueryDecoderInfo q;
        SceAvcdecDecoderInfo di;
        memset(&q, 0, sizeof(q));
        memset(&di, 0, sizeof(di));
        q.horizontal = init.horizontal;
        q.vertical = init.vertical;
        q.numOfRefFrames = init.numOfRefFrames;
        ret = sceAvcdecQueryDecoderMemSize(SCE_VIDEODEC_TYPE_HW_AVCDEC, &q, &di);
        if (ret >= 0) {
            SceSize sz = (di.frameMemSize + 0xFFFFF) & ~0xFFFFF;
            v->memblock = sceKernelAllocMemBlock("vt_avcdec", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, sz, NULL);
            if (v->memblock >= 0) {
                sceKernelGetMemBlockBase(v->memblock, &v->ctrl.frameBuf.pBuf);
                v->ctrl.frameBuf.size = sz;
                ret = sceAvcdecCreateDecoder(SCE_VIDEODEC_TYPE_HW_AVCDEC, &v->ctrl, &q);
                if (ret >= 0) {
                    v->created = 1;
                    break;
                }
                sceKernelFreeMemBlock(v->memblock);
                v->memblock = -1;
            } else {
                ret = v->memblock;
            }
        }
        sceVideodecTermLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC);
        v->lib_init = 0;
    }
    if (!v->created) {
        snprintf(err, (size_t)errlen, "No se pudo iniciar el decodificador H.264 (0x%08X)", (unsigned)ret);
        LOGE("video: %s, %dx%d", err, v->w, v->h);
        vdec_close(v);
        return -1;
    }
    LOGI("video: decodificador H.264 %dx%d listo", v->w, v->h);
    return 0;
}

/* Looks at the first slice of an access unit: keyframe (IDR) and/or a frame no
 * other frame references (nal_ref_idc == 0), which can be skipped safely. */
static void au_info(const uint8_t *d, int n, int *idr, int *disposable)
{
    *idr = *disposable = 0;
    for (int i = 0; i + 3 < n; i++) {
        if (d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 1) {
            int type = d[i + 3] & 0x1F, ref = (d[i + 3] >> 5) & 3;
            if (type == 5) {
                *idr = 1;
                return;
            }
            if (type == 1) {
                *disposable = ref == 0;
                return;
            }
            i += 3;
        }
    }
}

/* ------------------------------------------------- decode thread + frame ring
 *
 * The decoder runs on its own thread (core 1) and writes pictures into a ring
 * of textures; the main thread only picks the frame that is due on the audio
 * clock and draws it. Before, decoding happened on the drawing thread straight
 * into the one texture on screen, so any stall in drawing (emotes, chat panel,
 * GPU waits) made the video late and it never caught up.
 */

#define MAX_SLOTS 8
#define DEC_PICS  3   /* an IDR can make the decoder output several pictures at once */

enum { SLOT_FREE, SLOT_DECODING, SLOT_READY, SLOT_SHOWN };

typedef struct {
    vita2d_texture *tex;
    int64_t pts;
    int w, h;
    int state;
} vslot_t;

typedef struct {
    vdec_t *v;
    const player_params_t *pp;
    vslot_t slot[MAX_SLOTS];
    int nslot;
    int ready[MAX_SLOTS];        /* READY slots in output (display) order */
    int nready;
    pthread_mutex_t lock;
    volatile int running, done;
    volatile int shown_any;      /* lag checks start once something is on screen */
    volatile int fatal;
    char fatal_msg[128];
    SceUID thread;

    /* stats, reset by the presenter every interval */
    volatile int st_aus, st_pics, st_multi, st_errors, st_undecoded, st_chat_skip, st_idr_jumps;
    volatile uint64_t st_dec_us, st_dec_max;
    volatile int64_t st_max_lag;
    volatile int total_pics, total_errors;
} vpipe_t;

static vpipe_t g_vp;

static int64_t pic_pts(const SceAvcdecPicture *pic)
{
    if (pic->info.pts.upper == 0xFFFFFFFF && pic->info.pts.lower == 0xFFFFFFFF)
        return TS_NOPTS;
    return (int64_t)(((uint64_t)pic->info.pts.upper << 32) | pic->info.pts.lower);
}

static int vdec_thread(SceSize args, void *argp)
{
    player_t *pl = &g_pl;
    vpipe_t *vp = &g_vp;
    vdec_t *v = vp->v;
    int skip_to_idr = 0, consecutive_err = 0;
    int elm = DEC_PICS; /* pictures offered per call; 1 if the firmware rejects more */
    (void)args; (void)argp;

    while (vp->running) {
        /* reserve DEC_PICS free textures (back-pressure when the ring is full) */
        int fr[DEC_PICS], nf = 0;
        pthread_mutex_lock(&vp->lock);
        for (int i = 0; i < vp->nslot && nf < DEC_PICS; i++)
            if (vp->slot[i].state == SLOT_FREE)
                fr[nf++] = i;
        if (nf == DEC_PICS)
            for (int k = 0; k < nf; k++)
                vp->slot[fr[k]].state = SLOT_DECODING;
        pthread_mutex_unlock(&vp->lock);
        if (nf < DEC_PICS) {
            sceKernelDelayThread(2000);
            continue;
        }

        packet_t *p = pq_get(&pl->vq, 20);
        int skip = 0;
        if (p) {
            int idr = 0, disposable = 0;
            au_info(p->data, p->size, &idr, &disposable);
            /* lag of the AU's decode time against the audio clock (dts: AUs arrive
             * in decode order; pts runs ahead and hid the real lag) */
            int64_t clk = clock_get(&pl->clock);
            int64_t lag = 0;
            if (clk != TS_NOPTS && p->dts != TS_NOPTS && vp->shown_any)
                lag = clk - p->dts;
            if (lag < 0 || lag > 60000 * PTS_PER_MS)
                lag = 0;
            if (lag > vp->st_max_lag)
                vp->st_max_lag = lag;
            int chat = vp->pp->chat_on && *vp->pp->chat_on;

            if (skip_to_idr && !idr) {
                skip = 1;
                vp->st_undecoded++;
            } else if (skip_to_idr) {
                skip_to_idr = 0;
                LOGI("video: reanudo en keyframe");
            } else if (lag > 1000 * PTS_PER_MS && !idr) {
                skip_to_idr = 1;
                skip = 1;
                vp->st_idr_jumps++;
                vp->st_undecoded++;
                LOGW("video: %.1f s de retraso, salto al siguiente keyframe", lag / PTS_PER_MS / 1000.0);
            } else if (lag > 150 * PTS_PER_MS && disposable) {
                skip = 1;
                vp->st_undecoded++;
            } else if (disposable && chat && vp->pp->fps > 40) {
                /* chat visible on a 60 fps stream: unreferenced frames (about half
                 * on Twitch) are not decoded, halving the decoder's work */
                skip = 1;
                vp->st_chat_skip++;
            }
        }
        if (!p || skip) {
            if (p)
                pkt_free(p);
            pthread_mutex_lock(&vp->lock);
            for (int k = 0; k < nf; k++)
                vp->slot[fr[k]].state = SLOT_FREE;
            pthread_mutex_unlock(&vp->lock);
            continue;
        }

        SceAvcdecAu au;
        SceAvcdecArrayPicture arr;
        SceAvcdecPicture pic[DEC_PICS];
        SceAvcdecPicture *pics[DEC_PICS];
        memset(&au, 0, sizeof(au));
        memset(&arr, 0, sizeof(arr));
        memset(pic, 0, sizeof(pic));
        for (int k = 0; k < DEC_PICS; k++) {
            pic[k].size = sizeof(pic[k]);
            pic[k].frame.pixelType = SCE_AVCDEC_PIXELFORMAT_RGBA8888;
            pic[k].frame.framePitch = v->pitch;
            pic[k].frame.frameWidth = v->w;
            pic[k].frame.frameHeight = v->h;
            pic[k].frame.pPicture[0] = vita2d_texture_get_datap(vp->slot[fr[k]].tex);
            pics[k] = &pic[k];
        }
        arr.numOfElm = (uint32_t)elm;
        arr.pPicture = pics;
        au.es.pBuf = p->data;
        au.es.size = (uint32_t)p->size;
        if (p->pts != TS_NOPTS) {
            au.pts.upper = (uint32_t)((uint64_t)p->pts >> 32);
            au.pts.lower = (uint32_t)p->pts;
        } else {
            au.pts.upper = au.pts.lower = 0xFFFFFFFF;
        }
        if (p->dts != TS_NOPTS) {
            au.dts.upper = (uint32_t)((uint64_t)p->dts >> 32);
            au.dts.lower = (uint32_t)p->dts;
        } else {
            au.dts.upper = au.dts.lower = 0xFFFFFFFF;
        }

        uint64_t t0 = sceKernelGetProcessTimeWide();
        int r = sceAvcdecDecode(&v->ctrl, &au, &arr);
        uint64_t dt = sceKernelGetProcessTimeWide() - t0;
        int psize = p->size;
        pkt_free(p);
        vp->st_aus++;
        vp->st_dec_us += dt;
        if (dt > vp->st_dec_max)
            vp->st_dec_max = dt;

        int nout = 0;
        if (r < 0) {
            vp->st_errors++;
            if (++vp->total_errors <= 5)
                LOGW("video: error al decodificar 0x%08X (%d bytes)", (unsigned)r, psize);
            if (elm > 1 && vp->total_pics == 0 && consecutive_err >= 29) {
                /* not one picture yet: maybe numOfElm > 1 is not accepted
                 * (only numOfElm = 1 is used in public code) */
                LOGW("video: sin imagenes tras %d errores, pruebo con 1 imagen por llamada", consecutive_err + 1);
                elm = 1;
                skip_to_idr = 1;
                consecutive_err = 0;
            }
            if (++consecutive_err > 300) {
                snprintf(vp->fatal_msg, sizeof(vp->fatal_msg), "Error del decodificador H.264 (0x%08X)", (unsigned)r);
                vp->fatal = 1;
            }
        } else {
            consecutive_err = 0;
            nout = (int)arr.numOfOutput;
            if (nout > elm)
                nout = elm;
            if (nout > 1)
                vp->st_multi++;
            vp->st_pics += nout;
            if (nout > 0 && vp->total_pics == 0)
                LOGI("video: primera imagen decodificada %dx%d", (int)pic[0].frame.horizontalSize,
                     (int)pic[0].frame.verticalSize);
            vp->total_pics += nout;
        }

        pthread_mutex_lock(&vp->lock);
        for (int k = 0; k < DEC_PICS; k++) {
            vslot_t *s = &vp->slot[fr[k]];
            if (k < nout && vp->nready < MAX_SLOTS) {
                s->pts = pic_pts(&pic[k]);
                s->w = (int)pic[k].frame.horizontalSize;
                s->h = (int)pic[k].frame.verticalSize;
                s->state = SLOT_READY;
                vp->ready[vp->nready++] = fr[k];
            } else {
                s->state = SLOT_FREE;
            }
        }
        pthread_mutex_unlock(&vp->lock);
    }
    vp->done = 1;
    return sceKernelExitDeleteThread(0);
}

static void vpipe_free(vpipe_t *vp)
{
    vita2d_wait_rendering_done();
    for (int i = 0; i < vp->nslot; i++)
        if (vp->slot[i].tex)
            vita2d_free_texture(vp->slot[i].tex);
    vp->nslot = 0;
    pthread_mutex_destroy(&vp->lock);
}

static int vpipe_start(vpipe_t *vp, vdec_t *v, const player_params_t *pp, char *err, int errlen)
{
    memset(vp, 0, sizeof(*vp));
    vp->v = v;
    vp->pp = pp;
    pthread_mutex_init(&vp->lock, NULL);

    /* as many 1280x720 RGBA textures as fit in ~32 MB, between 4 and 8 */
    size_t frame_bytes = (size_t)v->w * v->h * 4;
    int want = (int)((32u * 1024 * 1024) / frame_bytes);
    if (want > MAX_SLOTS) want = MAX_SLOTS;
    /* the decoder reserves DEC_PICS free slots per call and one is on screen:
     * with fewer than DEC_PICS + 3 it can't run ahead and video stays late
     * after any hiccup (1080p). Fewer are still accepted if memory runs out. */
    if (want < DEC_PICS + 3) want = DEC_PICS + 3;
    for (int i = 0; i < want; i++) {
        vita2d_texture *t = vita2d_create_empty_texture_format(v->w, v->h, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR);
        if (!t)
            break;
        memset(vita2d_texture_get_datap(t), 0, (size_t)vita2d_texture_get_stride(t) * v->h);
        vp->slot[vp->nslot].tex = t;
        vp->slot[vp->nslot].state = SLOT_FREE;
        vp->nslot++;
    }
    if (vp->nslot < DEC_PICS + 1) {
        snprintf(err, (size_t)errlen, "Sin memoria para las texturas de vídeo");
        LOGE("video: solo %d texturas de %dx%d", vp->nslot, v->w, v->h);
        vpipe_free(vp);
        return -1;
    }
    v->pitch = vita2d_texture_get_stride(vp->slot[0].tex) / 4;

    vp->running = 1;
    vp->thread = sceKernelCreateThread("vt_vdec", vdec_thread, 0x10000100 - 10, 64 * 1024, 0,
                                       SCE_KERNEL_CPU_MASK_USER_1, NULL);
    if (vp->thread < 0 || sceKernelStartThread(vp->thread, 0, NULL) < 0) {
        snprintf(err, (size_t)errlen, "No se pudo crear el hilo de vídeo");
        LOGE("video: %s (0x%08X)", err, (unsigned)vp->thread);
        vp->running = 0;
        vpipe_free(vp);
        return -1;
    }
    LOGI("video: hilo de decodificacion con %d texturas", vp->nslot);
    return 0;
}

static void vpipe_stop(vpipe_t *vp)
{
    vp->running = 0;
    for (int i = 0; i < 300 && !vp->done; i++) /* pq_get times out every 20 ms */
        sceKernelDelayThread(10000);
}

/* ---------------------------------------------------------------- drawing */

#define OSD_US 5000000ULL

enum { PZ_NONE, PZ_BACK, PZ_CHAT, PZ_PANEL };

typedef struct {
    const player_params_t *pp;
    int osd;
    uint64_t osd_until;   /* 0 = fija hasta que se quite */
    int redraw;           /* algo cambio: dibujar aunque no haya imagen nueva */
    ui_input_t in;
    int dropped;
    const char *status;   /* centred message (buffering, ads...) or NULL */
} view_t;

static void view_open(view_t *vw)
{
    vw->osd = 1;
    vw->osd_until = sceKernelGetProcessTimeWide() + OSD_US;
    ui_zones_clear();
    ui_input_poll(&vw->in); /* lo que ya estaba pulsado no cuenta */
    vw->in.cancelled = 1;
}

static void toggle_chat(view_t *vw)
{
    const player_params_t *pp = vw->pp;
    if (!pp->chat_on || !pp->login)
        return;
    *pp->chat_on = !*pp->chat_on;
    if (*pp->chat_on && !chat_running())
        chat_start(pp->login);
    LOGI("chat %s", *pp->chat_on ? "visible" : "oculto");
    vw->redraw = 1;
}

/* Botones y pantalla tactil. Devuelve 1 si hay que salir. */
static int view_input(view_t *vw, uint64_t now)
{
    ui_input_poll(&vw->in);
    int down = vw->in.touching, z = ui_zone_hit(&vw->in, NULL);
    if ((vw->in.pressed & vw->pp->btn_back) || z == PZ_BACK)
        return 1;
    if (vw->in.pressed & SCE_CTRL_TRIANGLE) {
        vw->osd = !vw->osd;
        vw->osd_until = 0;
        vw->redraw = 1;
    }
    if (vw->in.pressed & SCE_CTRL_SQUARE)
        toggle_chat(vw);
    if (z == PZ_CHAT) {
        toggle_chat(vw);
        vw->osd_until = now + OSD_US;
    } else if (vw->in.tap && z != PZ_PANEL) { /* tocar el video muestra u oculta los controles */
        vw->osd = !vw->osd;
        vw->osd_until = now + OSD_US;
        vw->redraw = 1;
    }
    if (vw->osd && vw->osd_until && now > vw->osd_until && !down) {
        vw->osd = 0;
        vw->osd_until = 0;
        vw->redraw = 1;
    }
    return 0;
}

static void osd_button(const view_t *vw, int zone, int icon, int cx, int cy, unsigned color)
{
    ui_rrect(cx - 24, cy - 24, 48, 48, 24, ui_zone_down(&vw->in, zone, 0) ? color == C_PURPLE ? C_PURPLE_D : C_PANEL2 : color);
    ui_icon(icon, cx, cy, 26, C_WHITE);
    ui_zone(zone, 0, cx - 38, cy - 36, 76, 76);
}

static void draw_osd(const view_t *vw, int AW, int chat)
{
    const player_params_t *pp = vw->pp;
    char line[160];
    ui_gradient(0, 0, AW, 120, RGBA8(0, 0, 0, 215), RGBA8(0, 0, 0, 0));
    osd_button(vw, PZ_BACK, IC_BACK, 42, 42, RGBA8(40, 40, 46, 220));
    osd_button(vw, PZ_CHAT, IC_CHAT, AW - 42, 42, chat ? C_PURPLE : RGBA8(40, 40, 46, 220));

    int x = 82, maxw = AW - 82 - 84;
    vita2d_texture *av = pp->avatar ? img_get(pp->avatar) : NULL;
    if (av) {
        ui_rrect(x, 19, 46, 46, 23, C_PURPLE);
        ui_avatar(av, x + 23, 42, 21);
        x += 58;
        maxw -= 58;
    }
    ui_text_fit(F_BOLD, 20, x, 39, maxw, C_WHITE, pp->channel);
    if (pp->title && pp->title[0])
        ui_text_fit(F_REG, 15, x, 60, maxw, C_GREY, pp->title);

    ui_gradient(0, SCREEN_H - 90, AW, 90, RGBA8(0, 0, 0, 0), RGBA8(0, 0, 0, 200));
    int y = SCREEN_H - 42;
    ui_rrect(20, y, 100, 26, 12, C_RED);
    ui_text_center(F_BOLD, 13, 70, y + 18, C_WHITE, "EN DIRECTO");
    int qw = ui_text_w(F_BOLD, 13, pp->quality) + 22;
    ui_rrect(128, y, qw, 26, 12, RGBA8(60, 60, 68, 230));
    ui_text(F_BOLD, 13, 139, y + 18, C_WHITE, pp->quality);
    snprintf(line, sizeof(line), "Búfer %.1f s", pq_span(&g_pl.vq) / PTS_PER_MS / 1000.0);
    for (char *p = line; *p; p++)
        if (*p == '.' && p[2] == ' ') *p = ',';
    ui_text(F_REG, 14, 128 + qw + 12, y + 18, C_GREY, line);
    int w = 45 + ui_text_w(F_REG, 15, "Chat"); /* a la derecha: los botones fisicos */
    ui_hint_icon(AW - 20 - w - 45 - ui_text_w(F_REG, 15, "Salir"), y + 18, pp->btn_back == SCE_CTRL_CIRCLE ? IC_CIRCLE : IC_CROSS, "Salir");
    ui_hint_icon(AW - 4 - w, y + 18, IC_SQUARE, "Chat");
}

static void draw_view(const vslot_t *frame, view_t *vw)
{
    int chat = vw->pp->chat_on && *vw->pp->chat_on;
    int AW = chat ? SCREEN_W - CHAT_PANEL_W : SCREEN_W; /* video area width */

    img_frame(); /* emote textures (must run before start_drawing) */
    if (chat)
        chat_view_update(CHAT_PANEL_W, SCREEN_H, vw->pp->font, vw->pp->channel);
    ui_zones_clear();
    vita2d_start_drawing();
    vita2d_clear_screen();

    if (frame && frame->w > 0 && frame->h > 0) {
        /* visible size: playlist resolution if it fits, else decoder output size */
        int vis_w = (vw->pp->width > 0 && vw->pp->width <= frame->w) ? vw->pp->width : frame->w;
        int vis_h = (vw->pp->height > 0 && vw->pp->height <= frame->h) ? vw->pp->height : frame->h;
        float sx = (float)AW / vis_w;
        float sy = (float)SCREEN_H / vis_h;
        float s = sx < sy ? sx : sy;
        float dw = vis_w * s, dh = vis_h * s;
        vita2d_draw_texture_part_scale(frame->tex, (AW - dw) / 2, (SCREEN_H - dh) / 2,
                                       0, 0, vis_w, vis_h, s, s);
    }
    if (chat) {
        chat_view_draw(AW, 0);
        ui_zone(PZ_PANEL, 0, AW, 0, CHAT_PANEL_W, SCREEN_H);
    }
    if (vw->osd)
        draw_osd(vw, AW, chat);
    if (vw->status) {
        int tw = ui_text_w(F_BOLD, 18, vw->status) + 76;
        ui_rrect((AW - tw) / 2, SCREEN_H / 2 - 26, tw, 52, 26, RGBA8(10, 10, 14, 215));
        ui_spinner((AW - tw) / 2 + 32, SCREEN_H / 2, 10, C_LILAC);
        ui_text(F_BOLD, 18, (AW - tw) / 2 + 54, SCREEN_H / 2 + 6, C_WHITE, vw->status);
    }

    vita2d_end_drawing();
    vita2d_wait_rendering_done();
    img_free_trash(); /* the GPU is idle now: evicted emote textures can go */
    vita2d_swap_buffers();
}

/* ------------------------------------------------------------------- main */

int player_run(const player_params_t *pp, char *err, int errlen)
{
    player_t *pl = &g_pl;
    vpipe_t *vp = &g_vp;
    vdec_t vdec;
    view_t view;
    int ret = 0;

    memset(pl, 0, sizeof(*pl));
    memset(&view, 0, sizeof(view));
    view.pp = pp;
    err[0] = 0;
    pthread_mutex_init(&pl->clock.lock, NULL);

    if (vdec_open(&vdec, pp->width, pp->height, err, errlen) < 0)
        return -1;

    pq_init(&pl->vq, 900, 24 * 1024 * 1024);
    pq_init(&pl->aq, 1500, 2 * 1024 * 1024);

    if (vpipe_start(vp, &vdec, pp, err, errlen) < 0) {
        ret = -1;
        goto out_queues;
    }
    if (hls_start(&pl->hls, pp->url, &pl->vq, &pl->aq) < 0) {
        snprintf(err, (size_t)errlen, "No se pudo crear el hilo de descarga");
        LOGE("%s", err);
        ret = -1;
        pq_abort(&pl->vq);
        vpipe_stop(vp);
        vpipe_free(vp);
        goto out_queues;
    }

    pl->audio_running = 1;
    /* audio on core 2: it must never preempt the drawing thread on core 0 */
    pl->audio_thread = sceKernelCreateThread("vt_audio", audio_thread, 100, 64 * 1024, 0,
                                             SCE_KERNEL_CPU_MASK_USER_2, NULL);
    if (pl->audio_thread >= 0) {
        player_t *self = pl;
        sceKernelStartThread(pl->audio_thread, sizeof(self), &self);
    } else {
        LOGE("audio: no se pudo crear el hilo (0x%08X)", (unsigned)pl->audio_thread);
        pl->audio_done = 1;
        pl->audio_failed = 1;
    }

    if (pp->chat_on && *pp->chat_on && pp->login)
        chat_start(pp->login);
    img_set_deferred_free(1);

    view_open(&view);

    int cur = -1;                 /* slot on screen */
    int presented = 0, late_dropped = 0;
    uint64_t start_us = sceKernelGetProcessTimeWide();
    uint64_t last_draw = 0, last_tick = 0, last_stats = start_us;
    uint64_t last_present = 0, max_present_gap = 0;
    uint64_t draw_us = 0, draw_max = 0;
    unsigned draw_n = 0;
    int freerun_logged = 0, first_logged = 0;
    /* a frame is due when its pts is within half a frame of the clock */
    int64_t half = (int64_t)(90000.0 / ((pp->fps > 1 ? pp->fps : 30.0f) * 2.0f));

    for (;;) {
        uint64_t now_us = sceKernelGetProcessTimeWide();

        if (view_input(&view, now_us))
            break;
        if (view.redraw) {
            view.redraw = 0;
            last_draw = 0; /* redraw now */
        }
        if (now_us - last_tick > 1000000) {
            sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT); /* keep the screen on */
            last_tick = now_us;
        }
        if (now_us - last_stats > 10000000ULL) { /* every 10 s */
            int idec, iev, ifail, ifree;
            img_stats(&idec, &iev, &ifail, &ifree);
            LOGI("estado: %d AUs -> %d imagenes (%d multiples), %d mostradas, %d tarde, %d sin decodificar, "
                 "%d omitidas por chat, %d saltos, %d errores; cola video %.1f s, audio %.1f s, listas %d, "
                 "%d rebuffers, chat %s",
                 vp->st_aus, vp->st_pics, vp->st_multi, presented, late_dropped, vp->st_undecoded,
                 vp->st_chat_skip, vp->st_idr_jumps, vp->st_errors, pq_span(&pl->vq) / PTS_PER_MS / 1000.0,
                 pq_span(&pl->aq) / PTS_PER_MS / 1000.0, vp->nready, pl->rebuffers,
                 pp->chat_on && *pp->chat_on ? "visible" : "oculto");
            LOGI("tiempos: decodificar %.1f ms (max %.1f), dibujar %.1f ms (max %.1f), hueco max entre "
                 "imagenes %.0f ms, retraso max %.2f s; panel chat %d x %.1f ms; emotes: %d decodificados, "
                 "%d expulsados, %d fallidos, %d liberados",
                 vp->st_aus ? vp->st_dec_us / 1000.0 / vp->st_aus : 0.0, vp->st_dec_max / 1000.0,
                 draw_n ? draw_us / 1000.0 / draw_n : 0.0, draw_max / 1000.0, max_present_gap / 1000.0,
                 vp->st_max_lag / PTS_PER_MS / 1000.0, chat_view_renders(), chat_view_avg_ms_x10() / 10.0,
                 idec, iev, ifail, ifree);
            vp->st_aus = vp->st_pics = vp->st_multi = vp->st_errors = vp->st_undecoded = 0;
            vp->st_chat_skip = vp->st_idr_jumps = 0;
            vp->st_dec_us = vp->st_dec_max = 0;
            vp->st_max_lag = 0;
            presented = late_dropped = 0;
            draw_us = draw_max = max_present_gap = 0;
            draw_n = 0;
            last_stats = now_us;
        }
        if (pl->freerun && !freerun_logged) {
            LOGW("video: reloj sin audio (audio fallido o ausente)");
            freerun_logged = 1;
        }
        if (vp->fatal) {
            snprintf(err, (size_t)errlen, "%s", vp->fatal_msg);
            ret = -1;
            break;
        }
        /* end: everything shown, or the last frames can never become due (audio
         * ran out first, its clock stopped) and nothing was shown for 3 s */
        if (pl->hls.finished && pq_count(&pl->vq) == 0 &&
            (vp->nready == 0 ||
             (pq_count(&pl->aq) == 0 && now_us - (last_present ? last_present : start_us) > 3000000ULL))) {
            snprintf(err, (size_t)errlen, "%s", pl->hls.error[0] ? pl->hls.error : "El stream ha terminado");
            ret = -1;
            break;
        }

        /* status line */
        if (pl->hls.in_ad)
            view.status = "Saltando un anuncio...";
        else if (cur < 0 || pl->audio_buffering)
            view.status = "Cargando...";
        else
            view.status = NULL;

        /* no audio thread to drain it: a full audio queue would block the hls
         * thread in pq_put and starve the video */
        if (pl->audio_done && pq_count(&pl->aq) > 0)
            pq_flush(&pl->aq);

        /* clock: audio is master; without audio, run on wall time from the first frame */
        int64_t clk = clock_get(&pl->clock);
        {
            pthread_mutex_lock(&vp->lock);
            int64_t head = vp->nready ? vp->slot[vp->ready[0]].pts : TS_NOPTS;
            pthread_mutex_unlock(&vp->lock);
            if (!pl->freerun) {
                int no_audio = pl->audio_failed ||
                               (clk == TS_NOPTS && pq_count(&pl->aq) == 0 && pq_span(&pl->vq) > 3000 * PTS_PER_MS);
                if (no_audio && head != TS_NOPTS) {
                    clock_set(&pl->clock, head, INT64_MAX / 2);
                    pl->freerun = 1;
                    clk = head;
                }
            } else if (head != TS_NOPTS && clk != TS_NOPTS && clk - head > 1000 * PTS_PER_MS) {
                /* wall clock ran ahead (download stall): nothing would ever be on
                 * time again, the decoder would only show keyframes. Re-anchor. */
                clock_set(&pl->clock, head, INT64_MAX / 2);
                clk = head;
            }
        }

        /* pick the newest frame that is due; older due ones are dropped */
        int next = -1;
        if (clk != TS_NOPTS) {
            pthread_mutex_lock(&vp->lock);
            while (vp->nready > 0) {
                int h = vp->ready[0];
                int64_t hp = vp->slot[h].pts;
                int64_t d = hp == TS_NOPTS ? 0 : hp - clk;
                if (d > 5000 * PTS_PER_MS)
                    d = 0; /* broken timestamps: don't stall */
                if (d > half)
                    break; /* not due yet */
                if (vp->nready > 1) {
                    int64_t np = vp->slot[vp->ready[1]].pts;
                    if (np != TS_NOPTS && hp != TS_NOPTS && np - clk <= half && np - clk > -5000 * PTS_PER_MS) {
                        /* the following frame is due too: this one is late */
                        vp->slot[h].state = SLOT_FREE;
                        memmove(vp->ready, vp->ready + 1, sizeof(int) * (size_t)(vp->nready - 1));
                        vp->nready--;
                        late_dropped++;
                        view.dropped++;
                        continue;
                    }
                }
                next = h;
                memmove(vp->ready, vp->ready + 1, sizeof(int) * (size_t)(vp->nready - 1));
                vp->nready--;
                break;
            }
            pthread_mutex_unlock(&vp->lock);
        }

        if (next >= 0) {
            uint64_t t_draw = sceKernelGetProcessTimeWide();
            draw_view(&vp->slot[next], &view); /* ends with vita2d_wait_rendering_done() */
            uint64_t t_end = sceKernelGetProcessTimeWide();
            /* the GPU is done with the previous frame: give its texture back */
            pthread_mutex_lock(&vp->lock);
            if (cur >= 0)
                vp->slot[cur].state = SLOT_FREE;
            vp->slot[next].state = SLOT_SHOWN;
            pthread_mutex_unlock(&vp->lock);
            cur = next;
            vp->shown_any = 1;
            if (!first_logged) {
                LOGI("video: primer frame %dx%d tras %llu ms", vp->slot[cur].w, vp->slot[cur].h,
                     (unsigned long long)(t_end - start_us) / 1000ULL);
                first_logged = 1;
            }
            if (last_present && t_draw - last_present > max_present_gap)
                max_present_gap = t_draw - last_present;
            last_present = t_draw;
            last_draw = t_end;
            presented++;
            draw_us += t_end - t_draw;
            draw_n++;
            if (t_end - t_draw > draw_max)
                draw_max = t_end - t_draw;
        } else if (now_us - last_draw > 100000) {
            /* nothing new: keep the status/chat/OSD alive */
            draw_view(cur >= 0 ? &vp->slot[cur] : NULL, &view);
            last_draw = sceKernelGetProcessTimeWide();
        } else {
            sceKernelDelayThread(2000);
        }
    }

    LOGI("fin de reproduccion tras %llu s: %d imagenes, %d descartados, %d errores de video, %d rebuffers%s%s",
         (unsigned long long)(sceKernelGetProcessTimeWide() - start_us) / 1000000ULL, vp->total_pics,
         view.dropped, vp->total_errors, pl->rebuffers, ret < 0 ? ", motivo: " : " (salida del usuario)",
         ret < 0 ? err : "");

    /* teardown: unblock producers first, then stop threads */
    pq_abort(&pl->vq);
    pq_abort(&pl->aq);
    vpipe_stop(vp);
    chat_stop();
    hls_stop(&pl->hls);
    pl->audio_running = 0;
    for (int i = 0; i < 300 && !pl->audio_done; i++)
        sceKernelDelayThread(10000);
    vpipe_free(vp);

out_queues:
    pq_destroy(&pl->vq);
    pq_destroy(&pl->aq);
    vdec_close(&vdec);
    chat_view_free();
    img_set_deferred_free(0);
    pthread_mutex_destroy(&pl->clock.lock);
    return ret;
}
