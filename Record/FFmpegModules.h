#ifndef FFMPEGMODULES_H
#define FFMPEGMODULES_H

#include <QImage>
#include <QString>
#include <QMap>
#include <QDebug>
#include <QQueue>
#include <QMutex>
#include <QFile>
#include <QFileInfo>
#include <QStringList>
#include <QUuid>
#include <QThread>
#include <QWaitCondition>
#include <memory>
#include <vector>
#include <functional>
#include <algorithm>
#include <cmath>
#include <atomic>
#include <d3d11.h>
#include <wrl/client.h>
#include "RecorderConfig.h"

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/channel_layout.h>
#include <libavutil/time.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
}

// 辅助日志宏
#define LOG_MUX(msg) qDebug() << "[MUX_DEBUG] " << msg
#define LOG_IO(msg) qInfo() << "[IO_THREAD] " << msg
#define LOG_ENC(msg) qInfo() << "[ENCODER] " << msg
#define LOG_AUD(msg) qInfo() << "[AUDIO_DSP] " << msg

class FFHelper
{
public:
    static void logError(QString const& tag, int errCode)
    {
        char errBuf[AV_ERROR_MAX_STRING_SIZE] = {0};
        av_strerror(errCode, errBuf, AV_ERROR_MAX_STRING_SIZE);
        qCritical() << "[FFmpeg]" << tag << ":" << errBuf << "(Code:" << errCode << ")";
    }
};

// --- Muxer 基类 ---
class BaseMuxer
{
public:
    virtual ~BaseMuxer()
    {
        close();
    }
    virtual bool init(QString const& path, RecorderConfig const& config) = 0;

    virtual int writePacket(AVPacket* pkt, AVRational const& sourceTimeBase, bool isVideo)
    {
        if (!fmtCtx)
            return -1;
        AVStream* outStream = isVideo ? vStream : aStream;
        if (!outStream)
            return -1;

        AVPacket* localPkt = av_packet_clone(pkt);
        if (!localPkt)
            return -1;

        localPkt->stream_index = outStream->index;
        av_packet_rescale_ts(localPkt, sourceTimeBase, outStream->time_base);

        int ret = av_interleaved_write_frame(fmtCtx, localPkt);
        av_packet_free(&localPkt);
        return ret;
    }

    bool writeHeader()
    {
        m_headerWritten = fmtCtx && vStream && aStream && avformat_write_header(fmtCtx, nullptr) >= 0;
        return m_headerWritten;
    }

    virtual void close()
    {
        finalize();
    }

    virtual bool isNetworkStream() const
    {
        return false;
    }
    virtual bool tryReconnect()
    {
        return false;
    }

    AVFormatContext* getContext()
    {
        return fmtCtx;
    }
    AVStream* addStream(AVCodecContext const* codecCtx)
    {
        if (!fmtCtx)
            return nullptr;
        AVStream* st = avformat_new_stream(fmtCtx, nullptr);
        if (!st)
            return nullptr;
        avcodec_parameters_from_context(st->codecpar, codecCtx);
        return st;
    }
    void setStreams(AVStream* v, AVStream* a)
    {
        vStream = v;
        aStream = a;
    }

    // [New] 添加这些虚函数
    virtual AVStream* getStream(int index)
    {
        if (fmtCtx && index < (int)fmtCtx->nb_streams)
            return fmtCtx->streams[index];
        return nullptr;
    }

    // [New] 必须添加 writeFrame 接口
    virtual int writeFrame(AVPacket* packet)
    {
        if (!fmtCtx)
            return -1;
        QMutexLocker l(&m_mutex);
        return av_interleaved_write_frame(fmtCtx, packet);
    }

    virtual bool rotate(QString const& newPath)
    {
        return false;
    }

protected:
    // 打开文件失败或没有写完文件头时，不能调用 av_write_trailer。
    bool finalize()
    {
        if (!fmtCtx)
            return false;
        bool ok = m_headerWritten && av_write_trailer(fmtCtx) >= 0;
        if (fmtCtx->pb && !(fmtCtx->oformat->flags & AVFMT_NOFILE))
        {
            if (fmtCtx->pb->error < 0)
                ok = false;
            if (avio_closep(&fmtCtx->pb) < 0)
                ok = false;
        }
        avformat_free_context(fmtCtx);
        fmtCtx = nullptr;
        vStream = aStream = nullptr;
        m_headerWritten = false;
        return ok;
    }

    bool m_headerWritten = false;
    AVFormatContext* fmtCtx = nullptr;
    AVStream* vStream = nullptr;
    AVStream* aStream = nullptr;
    QString m_path;
    RecorderConfig m_config;  // 保存完整副本以备重连
    QMutex m_mutex;
    int64_t m_videoPtsOffset = 0;
    int64_t m_audioPtsOffset = 0;
};

class FileMuxer : public BaseMuxer
{
public:
    bool init(QString const& path, RecorderConfig const& config) override
    {
        m_config = config;
        QFileInfo info(path);
        m_path = info.absoluteFilePath();
        // 同名录像仍可能在上传，给新录像分配独立路径。
        if (info.exists())
        {
            m_path = info.absolutePath() + "/" + info.completeBaseName() + "_" +
                     QUuid::createUuid().toString(QUuid::Id128) + "." + info.suffix();
        }
        const QByteArray encoded = m_path.toUtf8();
        if (avformat_alloc_output_context2(&fmtCtx, nullptr, nullptr, encoded.constData()) < 0 ||
            !fmtCtx)
            return false;
        QFile reservation(m_path);
        if (!reservation.open(QIODevice::WriteOnly | QIODevice::NewOnly))
            return false;
        reservation.close();
        if (avio_open(&fmtCtx->pb, encoded.constData(), AVIO_FLAG_WRITE) < 0)
        {
            QFile::remove(m_path);
            return false;
        }
        LOG_IO("Recording to:" << m_path);
        return true;
    }

    void close() override
    {
        if (finalize() && m_hasVideo && !m_writeFailed)
            m_completedFiles.append(m_path);
    }

    QStringList completedFiles() const { return m_completedFiles; }

    // [New] 实现 writePacket 处理 PTS 重置
    int writePacket(AVPacket* pkt, AVRational const& sourceTimeBase, bool isVideo) override
    {
        if (!fmtCtx)
            return -1;
        AVStream* outStream = isVideo ? vStream : aStream;
        if (!outStream)
            return -1;

        AVPacket* localPkt = av_packet_clone(pkt);
        if (!localPkt)
            return -1;

        // --- 核心：减去偏移量，实现新文件时间戳归零 ---
        int64_t* offset = isVideo ? &m_videoPtsOffset : &m_audioPtsOffset;

        if (*offset == AV_NOPTS_VALUE)
            *offset = localPkt->pts == AV_NOPTS_VALUE ? 0 : localPkt->pts;

        if (localPkt->pts != AV_NOPTS_VALUE)
        {
            localPkt->pts -= *offset;
        }
        if (localPkt->dts != AV_NOPTS_VALUE)
        {
            localPkt->dts -= *offset;
        }

        localPkt->stream_index = outStream->index;
        av_packet_rescale_ts(localPkt, sourceTimeBase, outStream->time_base);

        int ret = av_interleaved_write_frame(fmtCtx, localPkt);
        av_packet_free(&localPkt);
        m_writeFailed |= ret < 0;
        m_hasVideo |= isVideo && ret >= 0;
        return ret;
    }

    // [New] 实现文件轮转
    bool rotate(QString const& newPath) override
    {
        if (!fmtCtx)
            return false;

        // 先准备新文件，打开失败时仍可继续写旧文件。
        FileMuxer next;
        if (!next.init(newPath, m_config))
            return false;
        auto copyStream = [&](AVStream* source) -> AVStream* {
            AVStream* stream = avformat_new_stream(next.fmtCtx, nullptr);
            if (!stream || avcodec_parameters_copy(stream->codecpar, source->codecpar) < 0)
                return nullptr;
            stream->time_base = source->time_base;
            return stream;
        };
        next.vStream = copyStream(vStream);
        next.aStream = copyStream(aStream);
        if (!next.writeHeader())
            return false;

        close();
        std::swap(fmtCtx, next.fmtCtx);
        std::swap(vStream, next.vStream);
        std::swap(aStream, next.aStream);
        std::swap(m_headerWritten, next.m_headerWritten);
        m_path = next.m_path;
        m_writeFailed = m_hasVideo = false;
        m_videoPtsOffset = m_audioPtsOffset = AV_NOPTS_VALUE;
        return true;
    }

private:
    QStringList m_completedFiles;
    bool m_hasVideo = false;
    bool m_writeFailed = false;
};

class StreamMuxer : public BaseMuxer
{
public:
    bool init(QString const& url, RecorderConfig const& config) override
    {
        m_path = url;
        m_config = config;
        return connectInternal();
    }

    bool isNetworkStream() const override
    {
        return true;
    }

    bool tryReconnect() override
    {
        if (fmtCtx)
        {
            if (fmtCtx->pb)
                avio_closep(&fmtCtx->pb);
        }
        LOG_IO("Attempting RTMP reconnect to: " << m_path);

        AVDictionary* opts = nullptr;
        applyNetworkOptions(&opts);

        int ret =
            avio_open2(&fmtCtx->pb, m_path.toStdString().c_str(), AVIO_FLAG_WRITE, nullptr, &opts);
        av_dict_free(&opts);

        if (ret < 0)
        {
            FFHelper::logError("Reconnect Failed", ret);
            return false;
        }
        LOG_IO("Reconnect SUCCESS!");
        return true;
    }

private:
    void applyNetworkOptions(AVDictionary** opts)
    {
        // [优化] 读写超时设置 (微秒)
        av_dict_set_int(opts, "rw_timeout", 3000000, 0);  // 3 seconds is enough

        // [优化] 开启 TCP_NODELAY，禁用 Nagle 算法，对低延迟至关重要
        av_dict_set(opts, "tcp_nodelay", "1", 0);

        // [优化] 遇到 EOF 或错误时尝试重连
        av_dict_set(opts, "reconnect", "1", 0);
        av_dict_set(opts, "reconnect_at_eof", "1", 0);
        av_dict_set(opts, "reconnect_streamed", "1", 0);
        av_dict_set(opts, "reconnect_delay_max", "2", 0);  // 重连等待不要太久

        // [关键优化] 减小 FFmpeg 内部的包缓冲。
        // 原来的 10000 包太大了，会导致网络抖动时 FFmpeg 内部积压数秒数据而不报错
        // 改为 100-200，一旦网络堵塞立即让上层感知
        av_dict_set(opts, "fifo_size", "50", 0);

        // [关键优化] 强制立即发送，不进行微缓冲
        av_dict_set(opts, "flush_packets", "1", 0);

        // [优化] 设置 Socket 发送缓冲区大小
        if (m_config.network.sendBufferSize > 0)
        {
            av_dict_set_int(opts, "send_buffer_size", m_config.network.sendBufferSize, 0);
        }
    }

    bool connectInternal()
    {
        // 默认 flv 用于 RTMP
        // [企业级优化] 设置低延迟推流参数
        AVDictionary* options = nullptr;

        // 1. 强制每包发送，不缓存
        av_dict_set(&options, "flush_packets", "1", 0);

        // 2. 降低 RTMP 内部缓冲
        av_dict_set(&options, "rtmp_buffer", "100", 0);  // 100ms
        av_dict_set(&options, "rtmp_live", "live", 0);

        // 3. TCP 无延迟 (禁用 Nagle 算法)
        av_dict_set(&options, "tcp_nodelay", "1", 0);

        // 4. 超时设置 (避免阻塞太久)
        av_dict_set(&options, "rw_timeout", "3000000", 0);  // 3秒超时

        int ret =
            avformat_alloc_output_context2(&fmtCtx, nullptr, "flv", m_path.toStdString().c_str());
        if (ret < 0 || !fmtCtx)
            return false;

        AVDictionary* opts = nullptr;
        applyNetworkOptions(&opts);

        if (!(fmtCtx->oformat->flags & AVFMT_NOFILE))
        {
            ret = avio_open2(
                &fmtCtx->pb, m_path.toStdString().c_str(), AVIO_FLAG_WRITE, nullptr, &opts);
            if (ret < 0)
            {
                av_dict_free(&opts);
                return false;
            }
        }
        av_dict_free(&opts);
        return true;
    }
};

struct AsyncPacket
{
    AVPacket* pkt = nullptr;
    AVRational timeBase;
    bool isVideo;
    bool isKeyFrame;
    QString splitNewPath = "";  // 分片后的新文件路径
};

class PacketQueue
{
public:
    void push(AsyncPacket p)
    {
        QMutexLocker lock(&m_mutex);
        m_queue.enqueue(p);
        m_cond.wakeOne();
    }

    AsyncPacket pop()
    {
        QMutexLocker lock(&m_mutex);
        while (m_queue.isEmpty() && !m_abort)
        {
            m_cond.wait(&m_mutex);
        }
        if (m_abort && m_queue.isEmpty())
            return {nullptr, {0, 0}, false, false};
        return m_queue.dequeue();
    }

    void abort()
    {
        QMutexLocker lock(&m_mutex);
        m_abort = true;
        m_cond.wakeAll();
    }

    int size()
    {
        QMutexLocker lock(&m_mutex);
        return m_queue.size();
    }

    void clear()
    {
        QMutexLocker lock(&m_mutex);
        while (!m_queue.isEmpty())
        {
            AsyncPacket p = m_queue.dequeue();
            if (p.pkt)
                av_packet_free(&p.pkt);
        }
        LOG_IO("Packet Queue Cleared.");
    }

    int dropNonKeyFrames()
    {
        QMutexLocker lock(&m_mutex);
        int dropped = 0;
        QQueue<AsyncPacket> newQueue;
        while (!m_queue.isEmpty())
        {
            AsyncPacket p = m_queue.dequeue();
            if (!p.isVideo || p.isKeyFrame)
            {
                newQueue.enqueue(p);  // 保留音频和关键帧
            }
            else
            {
                if (p.pkt)
                    av_packet_free(&p.pkt);
                dropped++;
            }
        }
        m_queue = newQueue;
        if (dropped > 0)
            LOG_IO("Smart Drop: " << dropped);
        return dropped;
    }

private:
    QQueue<AsyncPacket> m_queue;
    QMutex m_mutex;
    QWaitCondition m_cond;
    bool m_abort = false;
};

class StreamSender : public QThread
{
public:
    void setMuxers(std::vector<std::shared_ptr<BaseMuxer>> const& muxers)
    {
        m_muxers = muxers;
    }

    void pushPacket(AVPacket* pkt, AVRational tb, bool isVideo, QString const& splitPath = {})
    {
        AVPacket* clone = av_packet_clone(pkt);
        bool isKey = (pkt->flags & AV_PKT_FLAG_KEY);
        if (clone)
            m_queue.push({clone, tb, isVideo, isKey, splitPath});
    }

    void stop()
    {
        m_queue.push({nullptr, {0, 0}, false, false});
        wait();
    }

    int getQueueSize()
    {
        return m_queue.size();
    }
    void clearQueue()
    {
        m_queue.clear();
    }
    int smartDrop()
    {
        return m_queue.dropNonKeyFrames();
    }

    uint64_t getTotalBytesSent() const
    {
        return m_bytesSent.load();
    }

protected:
    void run() override
    {
        LOG_IO("Sender Thread Started.");
        std::vector<bool> muxerBroken(m_muxers.size(), false);
        int reconnectCounter = 0;

        while (true)
        {
            AsyncPacket p = m_queue.pop();
            if (p.pkt == nullptr)
                break;

            // 分片标记随关键帧排队，积压的旧包仍写入上一段。
            if (p.isVideo && p.isKeyFrame && !p.splitNewPath.isEmpty())
            {
                for (auto& muxer : m_muxers)
                {
                    if (!muxer->isNetworkStream() && !muxer->rotate(p.splitNewPath))
                        LOG_IO("Failed to split file:" << p.splitNewPath);
                }
            }

            if (++reconnectCounter > 30)
            {
                reconnectCounter = 0;
                for (size_t i = 0; i < m_muxers.size(); ++i)
                {
                    if (muxerBroken[i] && m_muxers[i]->isNetworkStream())
                    {
                        if (m_muxers[i]->tryReconnect())
                            muxerBroken[i] = false;
                    }
                }
            }

            for (size_t i = 0; i < m_muxers.size(); ++i)
            {
                if (muxerBroken[i])
                    continue;
                int packetSize = p.pkt->size;
                int ret = m_muxers[i]->writePacket(p.pkt, p.timeBase, p.isVideo);

                if (ret < 0)
                {
                    if (m_muxers[i]->isNetworkStream())
                    {
                        // [Fix] 增加详细错误日志
                        char errBuf[128] = {0};
                        av_strerror(ret, errBuf, sizeof(errBuf));
                        LOG_IO("Network Write Error: " << errBuf << " (" << ret << ")");

                        muxerBroken[i] = true;
                    }
                    else
                    {
                        static bool logOnce = false;
                        if (!logOnce)
                        {
                            FFHelper::logError("File Write", ret);
                            logOnce = true;
                        }
                    }
                }
                else
                {
                    if (m_muxers[i]->isNetworkStream())
                    {
                        m_bytesSent += packetSize;
                    }
                }
            }
            av_packet_free(&p.pkt);
        }
        for (auto& muxer : m_muxers)
            muxer->close();
        LOG_IO("Sender Thread Stopped.");
    }

private:
    PacketQueue m_queue;
    std::vector<std::shared_ptr<BaseMuxer>> m_muxers;
    std::atomic<uint64_t> m_bytesSent{0};
};

// --- VideoEncoder ---
class VideoEncoder
{
public:
    ~VideoEncoder()
    {
        close();
    }
    void close()
    {
        if (ctx)
        {
            avcodec_free_context(&ctx);
            ctx = nullptr;
        }
        if (pkt)
        {
            av_packet_free(&pkt);
            pkt = nullptr;
        }
        if (hwFramesRef)
        {
            av_buffer_unref(&hwFramesRef);
            hwFramesRef = nullptr;
        }
        if (hwDeviceRef)
        {
            av_buffer_unref(&hwDeviceRef);
            hwDeviceRef = nullptr;
        }
        m_isHardware = false;
    }

    // [Fix] 接收 VideoBaseConfig 和 TranscodeConfig
    bool init(VideoBaseConfig const& baseConf,
              TranscodeConfig const& transConf,
              ID3D11Device* d3dDevice = nullptr)
    {
        close();
        std::vector<QString> candidates;
        candidates.push_back(transConf.encoderName);
        if (transConf.hardwareFallback)
        {
            if (transConf.encoderName != "h264_nvenc")
                candidates.push_back("h264_nvenc");
            if (transConf.encoderName != "h264_amf")
                candidates.push_back("h264_amf");
            candidates.push_back("libx264");
        }
        for (auto const& name : candidates)
        {
            if (tryInitEncoder(name, baseConf, transConf, d3dDevice))
                return true;
            close();
        }
        return false;
    }

    bool isHardware() const
    {
        return m_isHardware;
    }
    void setBitrate(int64_t bitrate)
    {
        if (!ctx)
            return;
        ctx->bit_rate = bitrate;
        ctx->rc_min_rate = bitrate;
        ctx->rc_max_rate = bitrate;
        ctx->rc_buffer_size = (int)bitrate;
    }
    AVCodecContext* getContext()
    {
        return ctx;
    }
    AVBufferRef* getHWFramesRef()
    {
        return hwFramesRef;
    }
    AVPacket* encode(AVFrame* frame)
    {
        return sendAndReceive(frame);
    }
    AVPacket* flush()
    {
        return sendAndReceive(nullptr);
    }

private:
    bool tryInitEncoder(QString const& name,
                        VideoBaseConfig const& baseConf,
                        TranscodeConfig const& transConf,
                        ID3D11Device* d3dDevice)
    {
        // [AUDIT LOG] 开始尝试初始化编码器
        qInfo() << "[ENC_AUDIT] Trying Encoder:" << name;

        AVCodec const* codec = avcodec_find_encoder_by_name(name.toStdString().c_str());
        if (!codec)
        {
            qWarning() << "[ENC_AUDIT] Codec not found:" << name;
            return false;
        }

        ctx = avcodec_alloc_context3(codec);
        ctx->width = baseConf.outputResolution.width();
        ctx->height = baseConf.outputResolution.height();
        ctx->time_base = {1, (int)(baseConf.fps + 0.5)};
        ctx->framerate = {(int)(baseConf.fps + 0.5), 1};
        ctx->pix_fmt = AV_PIX_FMT_NV12;

        int64_t bitrate = (int64_t)transConf.bitrateKbps * 1000;
        int64_t maxBitrate = (int64_t)transConf.maxBitrateKbps * 1000;

        ctx->bit_rate = bitrate;
        ctx->gop_size = (int)(baseConf.fps * transConf.keyframeIntervalSec);

        // [企业级优化 1] 强制关闭 B 帧，这是 RTMP 低延迟的核心
        // 任何 B 帧都会导致播放器必须等待后续 P 帧到达才能解码，直接引入延迟
        ctx->max_b_frames = 0;

        // [企业级优化 2] 线程数设置
        // 设为 0 (自动) 在某些软编情况下可能开启 Frame Threading 导致一帧延迟
        // 如果追求极致延迟，可设为 1，但为了性能平衡，这里设为 0 配合 zerolatency 标志使用
        ctx->thread_count = 0;

        // [企业级优化 3] 缩减码率控制缓冲区 (VBV Buffer)
        // 默认 buffer 往往是 1-2秒，导致网络波动时数据在编码器内部积压。
        // 设为 0.5 秒或更小，迫使编码器在带宽受限时快速降低画质而不是堆积数据。
        ctx->rc_buffer_size = bitrate / 2;

        // [AUDIT LOG] 打印流控策略
        QString rcModeStr;
        if (transConf.rateControl == RateControlMode::CBR)
        {
            rcModeStr = "CBR";
            ctx->rc_min_rate = bitrate;
            ctx->rc_max_rate = bitrate;
            // CBR 下 buffer 可以稍大一点容忍波动，但为了低延迟这里依然保持较小
            ctx->rc_buffer_size = bitrate / 2;
        }
        else if (transConf.rateControl == RateControlMode::VBR)
        {
            rcModeStr = "VBR";
            ctx->rc_max_rate = maxBitrate;
            ctx->rc_buffer_size = maxBitrate;  // VBR下 buffer 也要限制
        }
        else if (transConf.rateControl == RateControlMode::CQP)
        {
            rcModeStr = "CQP";
            ctx->flags |= AV_CODEC_FLAG_QSCALE;
            ctx->global_quality = transConf.qualityLevel * FF_QP2LAMBDA;

            // [CRITICAL FIX] 针对 NVENC 显式开启 CQP 模式
            if (name.contains("nvenc"))
            {
                av_opt_set(ctx->priv_data, "rc", "constqp", 0);
                av_opt_set_int(ctx->priv_data, "qp", transConf.qualityLevel, 0);
                // 开启空间自适应量化，提升画质
                av_opt_set_int(ctx->priv_data, "spatial-aq", 1, 0);
            }

            // 保底码率：防止某些驱动下 CQP 失效回退到 0 码率
            if (ctx->bit_rate == 0)
                ctx->bit_rate = 10000000;  // 10Mbps
        }

        ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

        // ----------------------------------------------------------------------
        // [企业级优化 4] 针对不同编码器的低延迟参数深度调优
        // ----------------------------------------------------------------------

        // >>> 1. x264 软编优化
        if (name == "libx264")
        {
            // "zerolatency" 是核心，它会禁用 B 帧，去除 Lookahead，通过牺牲压缩率换取最低延迟
            av_opt_set(ctx->priv_data, "tune", "zerolatency", 0);

            // preset: superfast 够快且画质尚可，veryfast 也可以。ultrafast 画质损失较大。
            // NVENC 的 p1～p7 不能传给回退编码器 libx264。
            static const QStringList presets = {"ultrafast", "superfast", "veryfast", "faster",
                                                "fast", "medium", "slow", "slower", "veryslow", "placebo"};
            const QString preset = presets.contains(transConf.preset) ? transConf.preset : "veryfast";
            av_opt_set(ctx->priv_data, "preset", preset.toStdString().c_str(), 0);

            // 强制关键帧间隔，防止 scenecut (场景切换检测) 导致关键帧不可控，影响流畅度
            // x264-params: keyint=GOP:min-keyint=GOP:scenecut=0
            int gop = ctx->gop_size;
            if (gop <= 0)
                gop = 30;  // 保底
            QString x264Params = QString("keyint=%1:min-keyint=%1:scenecut=0").arg(gop);
            av_opt_set(ctx->priv_data, "x264-params", x264Params.toStdString().c_str(), 0);
        }
        // >>> 2. NVENC 硬编优化 (NVIDIA)
        else if (name.contains("nvenc"))
        {
            // 预设: p4 (medium) 平衡画质和速度，p1最快，p7画质最好
            av_opt_set(ctx->priv_data, "preset", "p4", 0);

            // 调优: ull (Ultra Low Latency) 是 NVENC 专门为直播设计的低延迟模式
            av_opt_set(ctx->priv_data, "tune", "ull", 0);

            // 强制 0 延迟缓冲
            av_opt_set(ctx->priv_data, "delay", "0", 0);

            // 如果是 CBR，开启严格 CBR 模式，防止码率突发
            if (transConf.rateControl == RateControlMode::CBR)
            {
                av_opt_set_int(ctx->priv_data, "cbr", 1, 0);
            }
        }
        // >>> 3. AMF 硬编优化 (AMD)
        else if (name.contains("amf"))
        {
            // 开启 AMD 的超低延迟模式
            av_opt_set(ctx->priv_data, "usage", "ultralowlatency", 0);
        }
        // >>> 4. QSV 硬编优化 (Intel)
        else if (name.contains("qsv"))
        {
            // 异步深度设为1，减少缓冲
            av_opt_set(ctx->priv_data, "async_depth", "1", 0);
        }

        // ----------------------------------------------------------------------

        // 硬件初始化部分 (保持不变)
        if (d3dDevice && name != "libx264")
        {
            int ret =
                av_hwdevice_ctx_create(&hwDeviceRef, AV_HWDEVICE_TYPE_D3D11VA, nullptr, nullptr, 0);
            if (ret >= 0)
            {
                hwFramesRef = av_hwframe_ctx_alloc(hwDeviceRef);
                if (hwFramesRef)
                {
                    AVHWFramesContext* framesCtx = (AVHWFramesContext*)hwFramesRef->data;
                    framesCtx->format = AV_PIX_FMT_D3D11;
                    framesCtx->sw_format = AV_PIX_FMT_NV12;
                    framesCtx->width = ctx->width;
                    framesCtx->height = ctx->height;
                    framesCtx->initial_pool_size = 20;
                    if (av_hwframe_ctx_init(hwFramesRef) >= 0)
                    {
                        ctx->hw_frames_ctx = av_buffer_ref(hwFramesRef);
                        ctx->pix_fmt = AV_PIX_FMT_D3D11;
                        m_isHardware = true;
                    }
                }
            }
        }
        if (!m_isHardware)
            ctx->pix_fmt = AV_PIX_FMT_NV12;

        // 设置通用 Profile (保持不变)
        if (!transConf.profile.isEmpty())
            av_opt_set(ctx->priv_data, "profile", transConf.profile.toStdString().c_str(), 0);

        // [AUDIT LOG] 详细输出最终参数
        qInfo() << "========== [ENC_AUDIT] CONFIG ==========";
        qInfo() << "  Codec:      " << name;
        qInfo() << "  Resolution: " << ctx->width << "x" << ctx->height;
        qInfo() << "  RC Mode:    " << rcModeStr;
        qInfo() << "  Bitrate:    " << ctx->bit_rate << " bps";
        qInfo() << "  MaxRate:    " << ctx->rc_max_rate;
        qInfo() << "  BufSize:    " << ctx->rc_buffer_size;
        qInfo() << "  GOP:        " << ctx->gop_size;
        qInfo() << "  Quality:    " << ctx->global_quality;
        qInfo() << "  Hardware:   " << (m_isHardware ? "Yes (D3D11)" : "No");
        qInfo() << "========================================";

        // Color Space 设置 (保持不变)
        if (baseConf.colorSpace == ColorSpace::Rec709)
        {
            ctx->colorspace = AVCOL_SPC_BT709;
            ctx->color_primaries = AVCOL_PRI_BT709;
            ctx->color_trc = AVCOL_TRC_BT709;
        }
        else
        {
            ctx->colorspace = AVCOL_SPC_SMPTE170M;
            ctx->color_primaries = AVCOL_PRI_SMPTE170M;
            ctx->color_trc = AVCOL_TRC_SMPTE170M;
        }
        if (baseConf.colorRange == ColorRange::Full)
        {
            ctx->color_range = AVCOL_RANGE_JPEG;
        }
        else
        {
            ctx->color_range = AVCOL_RANGE_MPEG;
        }

        int ret = avcodec_open2(ctx, codec, nullptr);
        if (ret < 0)
        {
            char errBuf[128];
            av_strerror(ret, errBuf, 128);
            qWarning() << "[ENC_AUDIT] Open Failed:" << errBuf;
            return false;
        }

        pkt = av_packet_alloc();
        qInfo() << "[ENC_AUDIT] Encoder Opened Successfully.";
        return true;
    }

    AVPacket* sendAndReceive(AVFrame* frame)
    {
        if (!ctx)
            return nullptr;
        int ret = avcodec_send_frame(ctx, frame);
        if (ret < 0 && ret != AVERROR_EOF)
            return nullptr;
        ret = avcodec_receive_packet(ctx, pkt);
        if (ret == 0)
            return av_packet_clone(pkt);
        return nullptr;
    }
    AVCodecContext* ctx = nullptr;
    AVPacket* pkt = nullptr;
    AVBufferRef* hwDeviceRef = nullptr;
    AVBufferRef* hwFramesRef = nullptr;
    bool m_isHardware = false;
};

class AudioEncoder
{
public:
    ~AudioEncoder()
    {
        if (ctx)
            avcodec_free_context(&ctx);
        if (pkt)
            av_packet_free(&pkt);
    }

    // [Fix] 接收 AudioConfig
    bool init(AudioConfig const& aConf)
    {
        AVCodec const* codec = avcodec_find_encoder_by_name(aConf.codecName.toStdString().c_str());
        if (!codec)
            codec = avcodec_find_encoder(AV_CODEC_ID_AAC);
        if (!codec)
            return false;
        ctx = avcodec_alloc_context3(codec);
        ctx->sample_rate = aConf.sampleRate;
        av_channel_layout_default(&ctx->ch_layout, aConf.channels);
        ctx->sample_fmt = codec->sample_fmts ? codec->sample_fmts[0] : AV_SAMPLE_FMT_FLTP;
        ctx->bit_rate = aConf.bitrate;
        ctx->time_base = {1, ctx->sample_rate};
        ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        if (avcodec_open2(ctx, codec, nullptr) < 0)
            return false;
        pkt = av_packet_alloc();
        return true;
    }
    AVCodecContext* getContext()
    {
        return ctx;
    }
    AVPacket* encode(AVFrame* frame)
    {
        return sendAndReceive(frame);
    }
    AVPacket* flush()
    {
        return sendAndReceive(nullptr);
    }

private:
    AVPacket* sendAndReceive(AVFrame* frame)
    {
        if (!ctx)
            return nullptr;
        int ret = avcodec_send_frame(ctx, frame);
        if (ret < 0 && ret != AVERROR_EOF)
            return nullptr;
        ret = avcodec_receive_packet(ctx, pkt);
        if (ret == 0)
            return av_packet_clone(pkt);
        return nullptr;
    }
    AVCodecContext* ctx = nullptr;
    AVPacket* pkt = nullptr;
};

// --- AudioDSP ---
class AudioDSP
{
    struct SourceCtx
    {
        AVAudioFifo* fifo = nullptr;
        SwrContext* swr = nullptr;
        std::vector<float> resampleBuffer;
        int lastInputRate = 0;
        int lastInputChannels = 0;
        float volume = 1.0f;
    };

public:
    ~AudioDSP()
    {
        clean();
    }

    void init(RecorderConfig const& config)
    {
        m_outRate = config.audio.sampleRate;
        m_outChannels = config.audio.channels;
    }

    void setSourceEnabled(int id, bool enable)
    {
        QMutexLocker lock(&m_mutex);
        m_enabledSources[id] = enable;
    }

    void setSourceVolume(int id, float volume)
    {
        QMutexLocker lock(&m_mutex);
        sources[id].volume = volume;
    }

    void pushData(int sourceId, QByteArray const& data, int inRate, int inChannels)
    {
        QMutexLocker lock(&m_mutex);
        if (!m_enabledSources.value(sourceId, false))
            return;

        SourceCtx& ctx = sources[sourceId];
        if (!ctx.swr || ctx.lastInputRate != inRate || ctx.lastInputChannels != inChannels)
        {
            if (ctx.swr)
                swr_free(&ctx.swr);
            AVChannelLayout outLayout;
            av_channel_layout_default(&outLayout, m_outChannels);
            AVChannelLayout inLayout;
            av_channel_layout_default(&inLayout, inChannels);
            swr_alloc_set_opts2(&ctx.swr,
                                &outLayout,
                                AV_SAMPLE_FMT_FLT,
                                m_outRate,
                                &inLayout,
                                AV_SAMPLE_FMT_FLT,
                                inRate,
                                0,
                                nullptr);
            if (swr_init(ctx.swr) < 0)
                return;
            if (ctx.fifo)
                av_audio_fifo_free(ctx.fifo);
            ctx.fifo = av_audio_fifo_alloc(AV_SAMPLE_FMT_FLT, m_outChannels, 4096);
            ctx.lastInputRate = inRate;
            ctx.lastInputChannels = inChannels;
        }
        int inSamples = data.size() / (inChannels * sizeof(float));
        uint8_t const* inputData[] = {(uint8_t const*)data.constData()};
        int outSamplesMax = av_rescale_rnd(
            swr_get_delay(ctx.swr, inRate) + inSamples, m_outRate, inRate, AV_ROUND_UP);
        ctx.resampleBuffer.resize(outSamplesMax * m_outChannels);
        uint8_t* output = reinterpret_cast<uint8_t*>(ctx.resampleBuffer.data());
        int convertedSamples = swr_convert(ctx.swr, &output, outSamplesMax, inputData, inSamples);
        if (convertedSamples > 0)
            av_audio_fifo_write(ctx.fifo, reinterpret_cast<void**>(&output), convertedSamples);
    }

    void drainResamplers()
    {
        QMutexLocker lock(&m_mutex);
        for (auto& source : sources)
        {
            if (!source.swr || !source.fifo)
                continue;
            source.resampleBuffer.resize(4096 * m_outChannels);
            uint8_t* output = reinterpret_cast<uint8_t*>(source.resampleBuffer.data());
            int count;
            while ((count = swr_convert(source.swr, &output, 4096, nullptr, 0)) > 0)
                av_audio_fifo_write(source.fifo, reinterpret_cast<void**>(&output), count);
        }
    }

    int popMixedData(float* outL, float* outR, int nbSamples, bool draining = false)
    {
        QMutexLocker lock(&m_mutex);
        memset(outL, 0, nbSamples * sizeof(float));
        memset(outR, 0, nbSamples * sizeof(float));
        if (tmpSize < nbSamples)
        {
            if (tmpBuf)
                delete[] tmpBuf;
            tmpBuf = new float[nbSamples * m_outChannels];
            tmpSize = nbSamples;
        }

        // 两个采集回调到达时间略有先后。至多等一帧，避免把同时的声音拼成先后两帧。
        // 某一路长时间没有数据时，另一路仍可持续输出。停录时直接取完余量。
        if (!draining && m_enabledSources.value(AUDIO_SOURCE_MIC) &&
            m_enabledSources.value(AUDIO_SOURCE_SYSTEM))
        {
            auto buffered = [this](int id) {
                auto* fifo = sources[id].fifo;
                return fifo ? av_audio_fifo_size(fifo) : 0;
            };
            const int mic = buffered(AUDIO_SOURCE_MIC);
            const int system = buffered(AUDIO_SOURCE_SYSTEM);
            if (qMin(mic, system) < nbSamples && qMax(mic, system) < 2 * nbSamples)
                return 0;
        }

        int mixedSamples = 0;
        for (auto key : sources.keys())
        {
            if (!m_enabledSources[key])
                continue;
            auto& s = sources[key];
            if (!s.fifo)
                continue;
            int available = av_audio_fifo_size(s.fifo);
            if (available == 0 || (!draining && available < nbSamples))
                continue;
            void* bufPtr = tmpBuf;
            int count = av_audio_fifo_read(s.fifo, &bufPtr, qMin(available, nbSamples));
            for (int i = 0; i < count; ++i)
            {
                outL[i] += tmpBuf[i * 2] * s.volume;
                outR[i] += tmpBuf[i * 2 + 1] * s.volume;
            }
            mixedSamples = qMax(mixedSamples, count);
        }
        if (!mixedSamples)
            return 0;

        for (int i = 0; i < nbSamples; ++i)
        {
            outL[i] = std::tanh(outL[i]);
            outR[i] = std::tanh(outR[i]);
        }
        return mixedSamples;
    }

    void clean()
    {
        QMutexLocker lock(&m_mutex);
        for (auto key : sources.keys())
        {
            if (sources[key].fifo)
            {
                av_audio_fifo_free(sources[key].fifo);
                sources[key].fifo = nullptr;
            }
            if (sources[key].swr)
            {
                swr_free(&sources[key].swr);
                sources[key].swr = nullptr;
            }
        }
        if (tmpBuf)
        {
            delete[] tmpBuf;
            tmpBuf = nullptr;
        }
        tmpSize = 0;
    }

private:
    QMap<int, SourceCtx> sources;
    QMap<int, bool> m_enabledSources;
    QMutex m_mutex;
    int m_outRate;
    int m_outChannels;
    float* tmpBuf = nullptr;
    int tmpSize = 0;
};

#endif  // FFMPEGMODULES_H
