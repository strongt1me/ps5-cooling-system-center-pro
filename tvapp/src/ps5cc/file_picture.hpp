// ps5cc - A picture of the file manager shown whole: zoomed, moved and turned (20.12.2026).
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The page asks for a PNG or JPEG with want() and Source::files_picture(); the worker fetches it
// (GET /api/v1/files/view), decodes it with decode_picture(), keeps the decoded picture with
// keep() and hands it turned to deliver(). A turn needs no new download: the worker turns what it
// keeps (original()). upload_pending() turns the delivered pixels into one texture on the GL side,
// drop() lets go of the picture and its texture when the page closes it. Nothing here touches GL:
// the texture calls come in as functions, so the tests need no context.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace hui::ps5cc
{

// The longest side of the texture: a camera photo is made smaller (16 MiB at most).
constexpr int kPictureEdge = 2048;
// What the console sends of a picture (GET /api/v1/files/view refuses more).
constexpr std::size_t kPictureMaxFile = 16u << 20;
// Pixels a picture may have before decoding: 16 MP take 64 MiB while they are made smaller.
constexpr std::int64_t kPictureMaxPixels = 16'000'000;
constexpr int kPictureMaxSide = 8192;
// How far "+" zooms in: eight times the fitted size.
constexpr float kPictureMaxZoom = 8.0f;

struct PictureRgba
{
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
};

// A PNG or JPEG by its name (the decoder knows these two).
bool is_picture_name(std::string_view name);

// PNG or JPEG bytes to RGBA, no side longer than max_edge. file_w and file_h get the size of the
// file's picture; error a sentence when it is none or too large (then the result is empty).
PictureRgba decode_picture(const std::uint8_t *bytes, std::size_t size, int max_edge, int *file_w,
                           int *file_h, std::string *error);
// Box-filters an RGBA picture down until no side is longer than max_edge (a smaller one is
// copied as it is).
PictureRgba fit_rgba(const std::uint8_t *rgba, int width, int height, int max_edge);
// Turned clockwise by quarter turns (0..3; other numbers are taken modulo 4).
PictureRgba rotate_rgba(const PictureRgba &picture, int quarters);

// The scale at which a picture of w x h fills the box without growing past its own pixels.
float picture_fit(float box_w, float box_h, int w, int h);
// How far the picture may be moved from the middle on one axis: half of what it is larger than
// the box, 0 when it is smaller.
float picture_pan_limit(float box, float shown);

// What the screen draws.
struct PictureShown
{
    std::string path;
    int quarters = 0;
    std::uint32_t texture = 0;
    int width = 0; // of the texture, turned
    int height = 0;
};

class FilePicture
{
  public:
    // Screen side: the picture the page shows now; drop() when it closes.
    void want(const std::string &path, int quarters);
    void drop();
    PictureShown shown() const;

    // Worker side.
    bool wanted(const std::string &path, int quarters) const;
    void keep(const std::string &path, std::shared_ptr<const PictureRgba> picture);
    std::shared_ptr<const PictureRgba> original(const std::string &path) const;
    void deliver(const std::string &path, int quarters, PictureRgba turned);

    // GL side, once a frame. create(reuse, w, h, rgba) fills `reuse` when it is not 0 and
    // returns it, or makes a new texture; destroy(texture) gives one back.
    using Create =
        std::function<std::uint32_t(std::uint32_t reuse, int, int, const std::uint8_t *)>;
    void upload_pending(const Create &create, const std::function<void(std::uint32_t)> &destroy);

  private:
    mutable std::mutex mutex_;
    std::string want_path_;
    int want_quarters_ = 0;
    std::string kept_path_;
    std::shared_ptr<const PictureRgba> kept_;
    std::string ready_path_;
    int ready_quarters_ = 0;
    PictureRgba ready_;
    bool has_ready_ = false;
    PictureShown shown_;
    bool release_ = false; // the texture is to go at the next upload_pending
};

FilePicture &file_picture();

} // namespace hui::ps5cc
