// ps5cc - A picture of the file manager shown whole: decoded, made smaller, turned, uploaded.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/file_picture.hpp"

#include "third_party/stb/image.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstring>

namespace hui::ps5cc
{

bool is_picture_name(std::string_view name)
{
    const std::size_t dot = name.find_last_of('.');
    if (dot == std::string_view::npos || dot == 0)
        return false;
    std::string ext(name.substr(dot + 1));
    for (char &c : ext)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext == "png" || ext == "jpg" || ext == "jpeg";
}

PictureRgba fit_rgba(const std::uint8_t *rgba, int width, int height, int max_edge)
{
    PictureRgba out;
    if (rgba == nullptr || width <= 0 || height <= 0 || max_edge <= 0)
        return out;
    const int longest = std::max(width, height);
    if (longest <= max_edge)
    {
        out.width = width;
        out.height = height;
        out.rgba.assign(rgba, rgba + static_cast<std::size_t>(width) * height * 4u);
        return out;
    }
    // integer sides with the shape kept; at least one pixel each
    out.width =
        std::max(1, static_cast<int>(static_cast<std::int64_t>(width) * max_edge / longest));
    out.height =
        std::max(1, static_cast<int>(static_cast<std::int64_t>(height) * max_edge / longest));
    out.rgba.resize(static_cast<std::size_t>(out.width) * out.height * 4u);
    // Each pixel is the mean of the source pixels it covers (a box filter): a photo made four
    // times smaller by taking every fourth pixel flickers with fine detail.
    for (int ty = 0; ty < out.height; ++ty)
    {
        const int y0 = static_cast<int>(static_cast<std::int64_t>(ty) * height / out.height);
        const int y1 = std::max(
            y0 + 1, static_cast<int>(static_cast<std::int64_t>(ty + 1) * height / out.height));
        for (int tx = 0; tx < out.width; ++tx)
        {
            const int x0 = static_cast<int>(static_cast<std::int64_t>(tx) * width / out.width);
            const int x1 = std::max(
                x0 + 1, static_cast<int>(static_cast<std::int64_t>(tx + 1) * width / out.width));
            std::uint64_t sum[4] = {0, 0, 0, 0};
            for (int y = y0; y < y1; ++y)
            {
                const std::uint8_t *row = rgba + (static_cast<std::size_t>(y) * width + x0) * 4u;
                for (int x = x0; x < x1; ++x, row += 4)
                {
                    sum[0] += row[0];
                    sum[1] += row[1];
                    sum[2] += row[2];
                    sum[3] += row[3];
                }
            }
            const auto count =
                static_cast<std::uint64_t>(x1 - x0) * static_cast<std::uint64_t>(y1 - y0);
            std::uint8_t *px =
                out.rgba.data() + (static_cast<std::size_t>(ty) * out.width + tx) * 4u;
            for (int c = 0; c < 4; ++c)
                px[c] = static_cast<std::uint8_t>((sum[c] + count / 2) / count);
        }
    }
    return out;
}

PictureRgba rotate_rgba(const PictureRgba &picture, int quarters)
{
    const int q = ((quarters % 4) + 4) % 4;
    if (q == 0 || picture.width <= 0 || picture.height <= 0 ||
        picture.rgba.size() != static_cast<std::size_t>(picture.width) * picture.height * 4u)
        return picture;
    PictureRgba out;
    const int w = picture.width;
    const int h = picture.height;
    out.width = q == 2 ? w : h;
    out.height = q == 2 ? h : w;
    out.rgba.resize(picture.rgba.size());
    const std::uint8_t *src = picture.rgba.data();
    std::uint8_t *dst = out.rgba.data();
    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            // where the pixel (x, y) lands, turned clockwise
            int nx = 0;
            int ny = 0;
            if (q == 1)
            {
                nx = h - 1 - y;
                ny = x;
            }
            else if (q == 2)
            {
                nx = w - 1 - x;
                ny = h - 1 - y;
            }
            else
            {
                nx = y;
                ny = w - 1 - x;
            }
            std::memcpy(dst + (static_cast<std::size_t>(ny) * out.width + nx) * 4u,
                        src + (static_cast<std::size_t>(y) * w + x) * 4u, 4u);
        }
    }
    return out;
}

PictureRgba decode_picture(const std::uint8_t *bytes, std::size_t size, int max_edge, int *file_w,
                           int *file_h, std::string *error)
{
    PictureRgba out;
    int w = 0;
    int h = 0;
    int channels = 0;
    if (file_w != nullptr)
        *file_w = 0;
    if (file_h != nullptr)
        *file_h = 0;
    const auto fail = [&](const char *why)
    {
        if (error != nullptr)
            *error = why;
        return PictureRgba{};
    };
    if (bytes == nullptr || size == 0)
        return fail("Die Datei ist leer.");
    if (size > kPictureMaxFile || size > static_cast<std::size_t>(INT_MAX))
        return fail("Das Bild ist größer als 16 MB. Im Browser lässt es sich ansehen.");
    // The size from the header first: a picture far too large is never decoded.
    if (stbi_info_from_memory(bytes, static_cast<int>(size), &w, &h, &channels) == 0 || w <= 0 ||
        h <= 0)
        return fail("Die Datei ist kein lesbares PNG- oder JPEG-Bild.");
    if (file_w != nullptr)
        *file_w = w;
    if (file_h != nullptr)
        *file_h = h;
    if (w > kPictureMaxSide || h > kPictureMaxSide ||
        static_cast<std::int64_t>(w) * h > kPictureMaxPixels)
        return fail("Das Bild hat mehr als 16 Megapixel. Im Browser lässt es sich ansehen.");
    unsigned char *pixels =
        stbi_load_from_memory(bytes, static_cast<int>(size), &w, &h, &channels, 4);
    if (pixels == nullptr)
        return fail("Die Datei ist kein lesbares PNG- oder JPEG-Bild.");
    out = fit_rgba(pixels, w, h, max_edge);
    stbi_image_free(pixels);
    if (out.rgba.empty())
        return fail("Die Datei ist kein lesbares PNG- oder JPEG-Bild.");
    return out;
}

float picture_fit(float box_w, float box_h, int w, int h)
{
    if (w <= 0 || h <= 0 || box_w <= 0.0f || box_h <= 0.0f)
        return 1.0f;
    return std::min({1.0f, box_w / static_cast<float>(w), box_h / static_cast<float>(h)});
}

float picture_pan_limit(float box, float shown)
{
    return std::max(0.0f, (shown - box) * 0.5f);
}

void FilePicture::want(const std::string &path, int quarters)
{
    std::lock_guard<std::mutex> lock(mutex_);
    want_path_ = path;
    want_quarters_ = ((quarters % 4) + 4) % 4;
}

void FilePicture::drop()
{
    std::lock_guard<std::mutex> lock(mutex_);
    want_path_.clear();
    want_quarters_ = 0;
    kept_path_.clear();
    kept_.reset();
    has_ready_ = false;
    ready_ = PictureRgba{};
    ready_path_.clear();
    shown_.path.clear(); // the texture itself goes at the next upload_pending (the GL side)
    release_ = true;
}

PictureShown FilePicture::shown() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return shown_;
}

bool FilePicture::wanted(const std::string &path, int quarters) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return !path.empty() && path == want_path_ && ((quarters % 4) + 4) % 4 == want_quarters_;
}

void FilePicture::keep(const std::string &path, std::shared_ptr<const PictureRgba> picture)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (path != want_path_) // closed or another picture meanwhile: not kept
        return;
    kept_path_ = path;
    kept_ = std::move(picture);
}

std::shared_ptr<const PictureRgba> FilePicture::original(const std::string &path) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return path == kept_path_ ? kept_ : nullptr;
}

void FilePicture::deliver(const std::string &path, int quarters, PictureRgba turned)
{
    std::lock_guard<std::mutex> lock(mutex_);
    const int q = ((quarters % 4) + 4) % 4;
    if (path != want_path_ || q != want_quarters_ || turned.rgba.empty())
        return;
    ready_ = std::move(turned);
    ready_path_ = path;
    ready_quarters_ = q;
    has_ready_ = true;
}

void FilePicture::upload_pending(const Create &create,
                                 const std::function<void(std::uint32_t)> &destroy)
{
    PictureRgba ready;
    std::string path;
    int quarters = 0;
    std::uint32_t reuse = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (release_)
        {
            release_ = false;
            if (shown_.texture != 0 && destroy)
                destroy(shown_.texture);
            shown_ = PictureShown{};
        }
        if (!has_ready_)
            return;
        has_ready_ = false;
        ready = std::move(ready_);
        ready_ = PictureRgba{};
        path = ready_path_;
        quarters = ready_quarters_;
        reuse = shown_.texture;
    }
    // outside the lock: the upload of 16 MiB takes a moment, the worker may keep going meanwhile
    const std::uint32_t texture = create(reuse, ready.width, ready.height, ready.rgba.data());
    std::lock_guard<std::mutex> lock(mutex_);
    shown_.texture = texture;
    if (release_ || path != want_path_)
        return; // dropped while it was uploaded: the next call gives the texture back
    shown_.path = path;
    shown_.quarters = quarters;
    shown_.width = ready.width;
    shown_.height = ready.height;
}

FilePicture &file_picture()
{
    static FilePicture instance;
    return instance;
}

} // namespace hui::ps5cc
