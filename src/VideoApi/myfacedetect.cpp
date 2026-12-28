#include "myfacedetect.h"

#include <QDebug>
#include <QFile>
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace {
// The bundled opencv_world has core and imgproc but no objdetect. Evaluate
// just the upright, single-split Haar model shipped with this application.
constexpr int kWindow = 24;
constexpr int kSampleEdge = 384;
constexpr int kMinVotes = 5;
constexpr double kScaleStep = 1.095;

struct FeatureRect {
    int x, y, width, height, weight;

    int score(const int *window, int stride) const
    {
        const int *top = window + y * stride + x;
        const int *bottom = top + height * stride;
        return (bottom[width] - bottom[0] - top[width] + top[0]) * weight;
    }
};

struct Stump {
    std::array<FeatureRect, 3> rects{};
    float threshold, left, right;
};

struct Stage {
    std::vector<Stump> stumps;
    float threshold;
};

using Cascade = std::vector<Stage>;

Cascade loadCascade()
{
    QFile model(QStringLiteral(":/models/haarcascade_frontalface_default.xml"));
    if (!model.open(QIODevice::ReadOnly)) return {};
    const cv::FileStorage storage(model.readAll().toStdString(),
                                  cv::FileStorage::READ | cv::FileStorage::MEMORY);
    const auto cascade = storage["cascade"];
    if (cascade["featureType"].string() != "HAAR" || int(cascade["width"]) != kWindow
        || int(cascade["height"]) != kWindow) return {};

    std::vector<std::array<FeatureRect, 3>> features;
    for (const auto &node : cascade["features"]) {
        const auto rects = node["rects"];
        if (int(node["tilted"]) != 0 || rects.size() < 2 || rects.size() > 3) return {};
        auto &feature = features.emplace_back();
        int i = 0;
        for (const auto &r : rects) {
            if (r.size() != 5) return {};
            FeatureRect rect{int(r[0]), int(r[1]), int(r[2]), int(r[3]), int(r[4])};
            if (rect.x < 0 || rect.y < 0 || rect.width <= 0 || rect.height <= 0
                || rect.x > kWindow - rect.width || rect.y > kWindow - rect.height) return {};
            feature[i++] = rect;
        }
    }

    Cascade stages;
    for (const auto &node : cascade["stages"]) {
        auto &stage = stages.emplace_back();
        stage.threshold = float(node["stageThreshold"]);
        for (const auto &weak : node["weakClassifiers"]) {
            const auto split = weak["internalNodes"];
            const auto leaves = weak["leafValues"];
            if (split.size() != 4 || int(split[0]) != 0 || int(split[1]) != -1
                || leaves.size() != 2) return {};
            const int index = int(split[2]);
            if (index < 0 || size_t(index) >= features.size()) return {};
            stage.stumps.push_back({features[index], float(split[3]), float(leaves[0]), float(leaves[1])});
        }
        if (stage.stumps.empty()) return {};
    }
    return stages;
}

bool isFace(const Cascade &cascade, const int *sum, const double *squared, int stride)
{
    // Normalize the features using the inner 22x22 pixels, excluding the border.
    constexpr int side = kWindow - 2;
    constexpr int area = side * side;
    const auto innerSum = [stride](const auto *p) {
        p += stride + 1;
        return p[side * stride + side] - p[side * stride] - p[side] + p[0];
    };
    const double total = innerSum(sum);
    const double variance = area * innerSum(squared) - total * total;
    if (variance < (area * 8.0) * (area * 8.0)) return false;
    const float norm = float(std::sqrt(variance));
    for (const auto &stage : cascade) {
        float score = 0;
        for (const auto &stump : stage.stumps) {
            const auto &r = stump.rects;
            int value = r[0].score(sum, stride) + r[1].score(sum, stride);
            if (r[2].weight) value += r[2].score(sum, stride);
            score += value < stump.threshold * norm ? stump.left : stump.right;
        }
        if (score < stage.threshold) return false;
    }
    return true;
}

QList<QRectF> groupFaces(const std::vector<cv::Rect> &hits)
{
    // A real face should match several nearby windows and scales.
    std::vector<int> labels;
    const int count = cv::partition(hits, labels, [](const cv::Rect &a, const cv::Rect &b) {
        return (a & b).area() > 0.52 * qMax(a.area(), b.area());
    });
    struct Group { int x = 0, y = 0, width = 0, votes = 0; };
    std::vector<Group> groups(count);
    for (size_t i = 0; i < hits.size(); ++i) {
        Group &g = groups[labels[i]];
        g.x += hits[i].x;
        g.y += hits[i].y;
        g.width += hits[i].width;
        ++g.votes;
    }
    // A smaller window over one eye may pass independently. Keep the
    // strongest cluster when it already covers most of another candidate.
    std::sort(groups.begin(), groups.end(), [](const Group &a, const Group &b) {
        return a.votes > b.votes;
    });
    QList<QRectF> faces;
    for (const auto &g : groups) {
        if (g.votes < kMinVotes) break;
        const double scale = 1.0 / g.votes;
        const QRectF face(g.x * scale, g.y * scale, g.width * scale, g.width * scale);
        const auto duplicate = [&face](const QRectF &other) {
            const auto overlap = face.intersected(other);
            const double side = qMin(face.width(), other.width());
            return overlap.width() * overlap.height() > 0.55 * side * side;
        };
        if (std::none_of(faces.cbegin(), faces.cend(), duplicate)) faces.append(face);
    }
    return faces;
}
} // namespace

QList<QRectF> MyFaceDetect::detect(const QImage &frame)
{
    if (frame.width() < kWindow || frame.height() < kWindow) return {};
    try {
        static const Cascade cascade = loadCascade();
        if (cascade.empty()) return {};
        const QImage rgb = frame.convertToFormat(QImage::Format_RGB888);
        const cv::Mat source(rgb.height(), rgb.width(), CV_8UC3,
                             const_cast<uchar *>(rgb.constBits()), rgb.bytesPerLine());
        const double reduction = qMin(1.0, double(kSampleEdge) / qMax(source.cols, source.rows));
        if (qMin(source.cols, source.rows) * reduction < kWindow) return {};
        cv::Mat sample, gray;
        cv::resize(source, sample, {}, reduction, reduction, cv::INTER_LINEAR);
        // Each window normalizes its own contrast. Global equalization can
        // erase facial details when a plain wall fills most of the frame.
        cv::cvtColor(sample, gray, cv::COLOR_RGB2GRAY);

        std::vector<cv::Rect> hits;
        cv::Mat level, sum, squared;
        for (double scale = 1.0; ; scale *= kScaleStep) {
            const cv::Size size(qRound(gray.cols / scale), qRound(gray.rows / scale));
            if (size.width < kWindow || size.height < kWindow) break;
            cv::resize(gray, level, size, 0, 0, cv::INTER_LINEAR);
            cv::integral(level, sum, squared, CV_32S, CV_64F);
            const double toFrame = scale / reduction;
            const int width = qRound(kWindow * toFrame);
            // A single pixel in the smaller levels spans several camera pixels.
            const int step = scale >= 2.0 ? 1 : 2;
            for (int y = 0; y <= level.rows - kWindow; y += step) {
                for (int x = 0; x <= level.cols - kWindow; x += step) {
                    if (isFace(cascade, sum.ptr<int>(y) + x, squared.ptr<double>(y) + x, sum.cols))
                        hits.emplace_back(qRound(x * toFrame), qRound(y * toFrame), width, width);
                }
            }
        }
        return groupFaces(hits);
    } catch (const cv::Exception &error) {
        qWarning() << "Camera face detection failed:" << error.what();
        return {};
    }
}
