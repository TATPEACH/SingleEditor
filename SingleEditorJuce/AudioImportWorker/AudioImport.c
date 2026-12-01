// Single Editor's local audio-import worker. Links to the unmodified FFmpeg
// DLLs already distributed beside vgmstream. The parent owns staging and limits.
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/log.h>
#include <libavutil/mathematics.h>
#include <libswresample/swresample.h>

typedef struct {
    FILE *output;
    AVCodecContext *decoder;
    SwrContext *convert;
    AVFrame *frame;
    AVPacket *pcm;
    int64_t written, limit;
} AudioImport;

// The distributed decoder has no file protocols or WAV muxer. Supply one
// local seekable stream and write a standard WAVEFORMATEXTENSIBLE float WAV.
static int read_local(void *file, uint8_t *data, int bytes) {
    size_t count = fread(data, 1, (size_t)bytes, file);
    return count ? (int)count : (ferror(file) ? AVERROR(EIO) : AVERROR_EOF);
}

static int64_t seek_local(void *file, int64_t offset, int whence) {
    if (whence == AVSEEK_SIZE) {
        int64_t here = _ftelli64(file);
        if (here < 0 || _fseeki64(file, 0, SEEK_END) != 0) return AVERROR(EIO);
        int64_t size = _ftelli64(file);
        return _fseeki64(file, here, SEEK_SET) == 0 ? size : AVERROR(EIO);
    }
    whence &= ~AVSEEK_FORCE;
    if (whence != SEEK_SET && whence != SEEK_CUR && whence != SEEK_END) return AVERROR(EINVAL);
    return _fseeki64(file, offset, whence) == 0 ? _ftelli64(file) : AVERROR(EIO);
}

#pragma pack(push, 1)
typedef struct {
    char riff[4]; uint32_t riff_size; char wave_fmt[8]; uint32_t fmt_size;
    uint16_t format, channels; uint32_t rate, byte_rate;
    uint16_t alignment, bits, extra, valid_bits; uint32_t mask;
    uint8_t guid[16]; char data[4]; uint32_t data_size;
} WaveHeader;
#pragma pack(pop)
_Static_assert(sizeof(WaveHeader) == 68, "float WAV header layout");

static int write_header(AudioImport *job) {
    const AVChannelLayout *layout = &job->decoder->ch_layout;
    const uint32_t stride = (uint32_t)layout->nb_channels * 4;
    const uint32_t size = (uint32_t)(job->written * stride);
    const uint32_t rate = (uint32_t)job->decoder->sample_rate;
    const uint32_t mask = layout->order == AV_CHANNEL_ORDER_NATIVE && layout->u.mask <= UINT32_MAX
        ? (uint32_t)layout->u.mask : 0;
    const WaveHeader header = { {'R','I','F','F'}, size + 60, {'W','A','V','E','f','m','t',' '}, 40,
        0xfffe, (uint16_t)layout->nb_channels, rate, rate * stride, (uint16_t)stride, 32, 22, 32, mask,
        {3,0,0,0,0,0,16,0,128,0,0,170,0,56,155,113}, {'d','a','t','a'}, size };
    return _fseeki64(job->output, 0, SEEK_SET) == 0 && fwrite(&header, 1, sizeof(header), job->output) == sizeof(header);
}

static int receive_audio(AudioImport *job) {
    int rc;
    while ((rc = avcodec_receive_frame(job->decoder, job->frame)) >= 0) {
        AVFrame *frame = job->frame;
        if (frame->sample_rate != job->decoder->sample_rate
            || av_channel_layout_compare(&frame->ch_layout, &job->decoder->ch_layout) != 0
            || frame->format != job->decoder->sample_fmt) return AVERROR_INVALIDDATA;
        int count = frame->nb_samples;
        if (job->limit >= 0 && count > job->limit - job->written)
            count = (int)(job->limit - job->written);
        if (count > 0) {
            const int stride = job->decoder->ch_layout.nb_channels * (int)sizeof(float);
            if (count > INT_MAX / stride || job->written + count > (UINT32_MAX - 4096) / stride)
                return AVERROR(EFBIG);
            AVPacket *pcm = job->pcm;
            rc = av_new_packet(pcm, count * stride);
            if (rc < 0) return rc;
            uint8_t *destination[] = { pcm->data };
            rc = swr_convert(job->convert, destination, count, (const uint8_t **)frame->extended_data, count);
            if (rc != count) return AVERROR_INVALIDDATA;
            if (fwrite(pcm->data, 1, pcm->size, job->output) != (size_t)pcm->size) return AVERROR(EIO);
            av_packet_unref(pcm);
            job->written += count;
        }
        av_frame_unref(frame);
    }
    return rc == AVERROR(EAGAIN) || rc == AVERROR_EOF ? 0 : rc;
}

static int decode_file(FILE *source, const wchar_t *destination, int m4a) {
    AVFormatContext *input = avformat_alloc_context();
    AVIOContext *io = NULL;
    AVDictionary *options = NULL;
    AVPacket *packet = NULL;
    AudioImport job = {0};
    int success = 0;
    job.limit = -1;
    if (!input) goto done;
    uint8_t *buffer = av_malloc(32768);
    if (!buffer) goto done;
    io = avio_alloc_context(buffer, 32768, 0, source, read_local, NULL, seek_local);
    if (!io) { av_free(buffer); goto done; }
    input->pb = io;
    input->flags |= AVFMT_FLAG_CUSTOM_IO;
    av_dict_set(&options, "protocol_whitelist", "", 0);
    av_dict_set(&options, "probesize", "8388608", 0);
    if (m4a) {
        av_dict_set(&options, "enable_drefs", "0", 0);
        av_dict_set(&options, "use_absolute_path", "0", 0);
    }
    const AVInputFormat *demuxer = av_find_input_format(m4a ? "mov" : "ogg");
    if (!demuxer || avformat_open_input(&input, NULL, demuxer, &options) < 0
        || avformat_find_stream_info(input, NULL) < 0) goto done;
    const AVCodec *codec = NULL;
    const int index = av_find_best_stream(input, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0);
    if (index < 0 || !codec) goto done;
    AVStream *track = input->streams[index];
    if (m4a ? codec->id != AV_CODEC_ID_AAC && codec->id != AV_CODEC_ID_ALAC
            : codec->id != AV_CODEC_ID_OPUS) goto done;
    job.decoder = avcodec_alloc_context3(codec);
    if (!job.decoder || avcodec_parameters_to_context(job.decoder, track->codecpar) < 0) goto done;
    job.decoder->pkt_timebase = track->time_base;
    job.decoder->thread_count = 1;
    if (avcodec_open2(job.decoder, codec, NULL) < 0) goto done;
    const int rate = job.decoder->sample_rate;
    const int channels = job.decoder->ch_layout.nb_channels;
    if (rate <= 0 || rate > 768000 || channels < 1 || channels > 32) goto done;
    // MP4 may declare a partial final AAC packet. Preserve the presentation
    // timeline after libavcodec has applied the demuxer's initial skip samples.
    const AVRational sample_time = {1, rate};
    if (m4a && track->duration > 0)
        job.limit = av_rescale_q(track->duration, track->time_base, sample_time);
    if (swr_alloc_set_opts2(&job.convert, &job.decoder->ch_layout, AV_SAMPLE_FMT_FLT, rate,
                            &job.decoder->ch_layout, job.decoder->sample_fmt, rate, 0, NULL) < 0
        || swr_init(job.convert) < 0) goto done;
    job.output = _wfopen(destination, L"wbx");
    if (!job.output || !write_header(&job)) goto done;
    job.frame = av_frame_alloc();
    job.pcm = av_packet_alloc();
    packet = av_packet_alloc();
    if (!job.frame || !job.pcm || !packet) goto done;
    int rc;
    while ((rc = av_read_frame(input, packet)) >= 0) {
        if (packet->stream_index == index
            && (avcodec_send_packet(job.decoder, packet) < 0 || receive_audio(&job) < 0)) goto done;
        av_packet_unref(packet);
    }
    if (rc != AVERROR_EOF || avcodec_send_packet(job.decoder, NULL) < 0
        || receive_audio(&job) < 0 || job.written == 0 || !write_header(&job)) goto done;
    success = 1;
done:
    if (job.output && fclose(job.output) != 0) success = 0;
    av_packet_free(&packet); av_packet_free(&job.pcm); av_frame_free(&job.frame);
    swr_free(&job.convert); avcodec_free_context(&job.decoder);
    avformat_close_input(&input); av_dict_free(&options);
    if (io) { av_freep(&io->buffer); avio_context_free(&io); }
    return success;
}

int wmain(int argc, wchar_t **argv) {
    av_log_set_level(AV_LOG_ERROR);
    if (argc != 4 || (wcscmp(argv[1], L"m4a") != 0 && wcscmp(argv[1], L"opus") != 0)
        || GetFileAttributesW(argv[3]) != INVALID_FILE_ATTRIBUTES) return 2;
    FILE *input = _wfopen(argv[2], L"rb");
    const int ok = input && decode_file(input, argv[3], wcscmp(argv[1], L"m4a") == 0);
    if (input) fclose(input);
    return ok ? 0 : 1;
}
