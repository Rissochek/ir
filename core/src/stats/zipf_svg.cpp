#include "ir/stats/zipf_svg.hpp"

#include <cmath>
#include <cstdio>

namespace ir {
namespace {

struct Scale {
    double x_min = 1.0;
    double x_max = 2.0;
    double y_min = 0.0;
    double y_max = 1.0;

    double to_px_x(double value, double left, double width) const {
        const double t = (std::log10(value) - std::log10(x_min)) /
                         (std::log10(x_max) - std::log10(x_min));
        return left + t * width;
    }

    double to_px_y(double value, double top, double height) const {
        const double clamped = value < y_min ? y_min : value;
        const double t = (std::log10(clamped) - std::log10(y_min)) /
                         (std::log10(y_max) - std::log10(y_min));
        return top + height - t * height;
    }
};

}

bool write_zipf_svg(const Vector<TermFrequency>& ranked, const ZipfFit& fit,
                    const ZipfPlotOptions& options, const char* path) {
    if (ranked.empty()) {
        return false;
    }
    FILE* out = std::fopen(path, "wb");
    if (out == nullptr) {
        return false;
    }

    const std::size_t from = options.rank_from == 0 ? 1 : options.rank_from;
    const std::size_t to =
        options.rank_to == 0 || options.rank_to > ranked.size() ? ranked.size() : options.rank_to;

    const double margin_left = 80.0;
    const double margin_right = 30.0;
    const double margin_top = 70.0;
    const double margin_bottom = 70.0;
    const double plot_width = static_cast<double>(options.width) - margin_left - margin_right;
    const double plot_height = static_cast<double>(options.height) - margin_top - margin_bottom;

    Scale scale;
    scale.x_min = static_cast<double>(from);
    scale.x_max = static_cast<double>(to);
    scale.y_min = 1.0;
    scale.y_max = 1.0;
    for (std::size_t i = from - 1; i < to; ++i) {
        const double frequency = static_cast<double>(ranked[i].frequency);
        if (frequency > scale.y_max) {
            scale.y_max = frequency;
        }
    }
    scale.y_max *= 1.1;

    std::fprintf(out, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
    std::fprintf(out,
                 "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%zu\" height=\"%zu\" "
                 "viewBox=\"0 0 %zu %zu\" font-family=\"Helvetica, Arial, sans-serif\">\n",
                 options.width, options.height, options.width, options.height);
    std::fprintf(out, "<rect width=\"100%%\" height=\"100%%\" fill=\"white\"/>\n");


    std::fprintf(out,
                 "<rect x=\"%.1f\" y=\"%.1f\" width=\"%.1f\" height=\"%.1f\" fill=\"#fafafa\" "
                 "stroke=\"#cccccc\"/>\n",
                 margin_left, margin_top, plot_width, plot_height);


    for (int power = 0; power <= 7; ++power) {
        const double value = std::pow(10.0, power);
        if (value < scale.x_min || value > scale.x_max) {
            continue;
        }
        const double x = scale.to_px_x(value, margin_left, plot_width);
        std::fprintf(out,
                     "<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" stroke=\"#e4e4e4\"/>\n",
                     x, margin_top, x, margin_top + plot_height);
        std::fprintf(out,
                     "<text x=\"%.1f\" y=\"%.1f\" font-size=\"12\" text-anchor=\"middle\" "
                     "fill=\"#555\">1e%d</text>\n",
                     x, margin_top + plot_height + 20, power);
    }
    for (int power = 0; power <= 9; ++power) {
        const double value = std::pow(10.0, power);
        if (value < scale.y_min || value > scale.y_max) {
            continue;
        }
        const double y = scale.to_px_y(value, margin_top, plot_height);
        std::fprintf(out,
                     "<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" stroke=\"#e4e4e4\"/>\n",
                     margin_left, y, margin_left + plot_width, y);
        std::fprintf(out,
                     "<text x=\"%.1f\" y=\"%.1f\" font-size=\"12\" text-anchor=\"end\" "
                     "fill=\"#555\">1e%d</text>\n",
                     margin_left - 8, y + 4, power);
    }


    std::fprintf(out,
                 "<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" stroke=\"#333\"/>\n",
                 margin_left, margin_top + plot_height, margin_left + plot_width,
                 margin_top + plot_height);
    std::fprintf(out, "<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" stroke=\"#333\"/>\n",
                 margin_left, margin_top, margin_left, margin_top + plot_height);


    std::fprintf(out, "<path d=\"");
    bool first = true;
    std::size_t step = 1;
    const std::size_t span = to - from + 1;
    if (span > 4000) {
        step = span / 4000;
    }
    for (std::size_t i = from - 1; i < to; i += step) {
        const double rank = static_cast<double>(i + 1);
        const double frequency = static_cast<double>(ranked[i].frequency);
        const double x = scale.to_px_x(rank, margin_left, plot_width);
        const double y = scale.to_px_y(frequency, margin_top, plot_height);
        std::fprintf(out, "%s%.2f,%.2f", first ? "M" : " L", x, y);
        first = false;
    }
    std::fprintf(out,
                 "\" fill=\"none\" stroke=\"#1f6feb\" stroke-width=\"1.6\" "
                 "stroke-linejoin=\"round\"/>\n");


    if (options.draw_fit && fit.points > 1) {
        double x1 = margin_left;
        double x2 = margin_left + plot_width;
        auto y_at = [&](double x_px) {
            const double log10_rank =
                std::log10(scale.x_min) +
                (x_px - margin_left) / plot_width * (std::log10(scale.x_max) - std::log10(scale.x_min));
            const double log10_freq = (fit.intercept + fit.slope * log10_rank * std::log(10.0)) / std::log(10.0);
            const double value = std::pow(10.0, log10_freq);
            return scale.to_px_y(value, margin_top, plot_height);
        };
        double y1 = y_at(x1);
        double y2 = y_at(x2);
        const double top = margin_top;
        const double bottom = margin_top + plot_height;


        auto clip_y = [&](double& x_from, double& y_from, double x_to, double y_to, double edge) {
            if ((y_from < edge && y_to < edge) || (y_from > edge && y_to > edge)) {
                return;
            }
            if (y_from == y_to) {
                return;
            }
            const bool outside = edge == top ? y_from < top : y_from > bottom;
            if (!outside) {
                return;
            }
            const double t = (edge - y_from) / (y_to - y_from);
            x_from += t * (x_to - x_from);
            y_from = edge;
        };
        clip_y(x1, y1, x2, y2, top);
        clip_y(x1, y1, x2, y2, bottom);
        clip_y(x2, y2, x1, y1, top);
        clip_y(x2, y2, x1, y1, bottom);
        std::fprintf(out,
                     "<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" stroke=\"#d1242f\" "
                     "stroke-width=\"1.6\" stroke-dasharray=\"7 5\"/>\n",
                     x1, y1, x2, y2);
    }


    std::fprintf(out,
                 "<text x=\"%.1f\" y=\"32\" font-size=\"19\" font-weight=\"bold\" fill=\"#111\">%s</text>\n",
                 margin_left, options.title);
    std::fprintf(out, "<text x=\"%.1f\" y=\"52\" font-size=\"12\" fill=\"#666\">%s</text>\n",
                 margin_left, options.subtitle);

    const double legend_x = margin_left + plot_width - 220;
    std::fprintf(out,
                 "<line x1=\"%.1f\" y1=\"20\" x2=\"%.1f\" y2=\"20\" stroke=\"#1f6feb\" "
                 "stroke-width=\"2\"/>\n",
                 legend_x, legend_x + 24);
    std::fprintf(out, "<text x=\"%.1f\" y=\"24\" font-size=\"12\" fill=\"#333\">наблюдение</text>\n",
                 legend_x + 30);
    std::fprintf(out, "<line x1=\"%.1f\" y1=\"40\" x2=\"%.1f\" y2=\"40\" stroke=\"#d1242f\" "
                      "stroke-width=\"2\" stroke-dasharray=\"6 4\"/>\n",
                 legend_x, legend_x + 24);
    std::fprintf(out, "<text x=\"%.1f\" y=\"44\" font-size=\"12\" fill=\"#333\">Ципф: "
                      "log f = %.3f %+.3f log r</text>\n",
                 legend_x + 30, fit.intercept / std::log(10.0), fit.slope);
    std::fprintf(out, "<text x=\"%.1f\" y=\"%zu\" font-size=\"12\" text-anchor=\"middle\" "
                      "fill=\"#555\">ранг терма, log</text>\n",
                 margin_left + plot_width / 2, options.height - 18);
    std::fprintf(out,
                 "<text x=\"18\" y=\"%.1f\" font-size=\"12\" text-anchor=\"middle\" fill=\"#555\" "
                 "transform=\"rotate(-90 18 %.1f)\">частота, log</text>\n",
                 margin_top + plot_height / 2, margin_top + plot_height / 2);
    std::fprintf(out, "</svg>\n");
    std::fclose(out);
    return true;
}

}
