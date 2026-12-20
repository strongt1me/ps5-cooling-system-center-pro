// ps5cc - Tests for a picture of the file manager: names, decoding, making smaller, turning,
// the fit and the hand-over to the GL side.
// Copyright (C) 2026 strongt1me
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ps5cc/file_picture.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace hui::ps5cc
{
namespace
{

// w x h pixels, each with its own colour: x in red, y in green.
PictureRgba numbered(int w, int h)
{
    PictureRgba p;
    p.width = w;
    p.height = h;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            p.rgba.push_back(static_cast<std::uint8_t>(x));
            p.rgba.push_back(static_cast<std::uint8_t>(y));
            p.rgba.push_back(0);
            p.rgba.push_back(255);
        }
    return p;
}

// The pixel (x, y) as "red,green".
std::string at(const PictureRgba &p, int x, int y)
{
    const std::size_t i = (static_cast<std::size_t>(y) * p.width + x) * 4u;
    return std::to_string(p.rgba[i]) + "," + std::to_string(p.rgba[i + 1]);
}

TEST(FilePicture, Names)
{
    EXPECT_TRUE(is_picture_name("Foto.jpg"));
    EXPECT_TRUE(is_picture_name("FOTO.JPEG"));
    EXPECT_TRUE(is_picture_name("Bildschirmfoto.Png"));
    EXPECT_FALSE(is_picture_name("Animation.gif"));
    EXPECT_FALSE(is_picture_name("Bild.webp"));
    EXPECT_FALSE(is_picture_name("jpg"));
    EXPECT_FALSE(is_picture_name(".png"));
    EXPECT_FALSE(is_picture_name("notes.txt"));
}

TEST(FilePicture, DecodesAPngAndRefusesTheRest)
{
    // one red pixel
    const std::uint8_t png[] = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48,
        0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x02, 0x00, 0x00,
        0x00, 0x90, 0x77, 0x53, 0xDE, 0x00, 0x00, 0x00, 0x0C, 0x49, 0x44, 0x41, 0x54, 0x08,
        0xD7, 0x63, 0xF8, 0xCF, 0xC0, 0x00, 0x00, 0x03, 0x01, 0x01, 0x00, 0x18, 0xDD, 0x8D,
        0xB0, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82};
    int w = 0;
    int h = 0;
    std::string error;
    const PictureRgba p = decode_picture(png, sizeof(png), kPictureEdge, &w, &h, &error);
    EXPECT_TRUE(error.empty()) << error;
    EXPECT_EQ(w, 1);
    EXPECT_EQ(h, 1);
    ASSERT_EQ(p.rgba.size(), 4u);
    EXPECT_EQ(p.rgba[0], 255);
    EXPECT_EQ(p.rgba[1], 0);
    EXPECT_EQ(p.rgba[3], 255);

    const std::uint8_t text[] = {'h', 'a', 'l', 'l', 'o'};
    EXPECT_TRUE(decode_picture(text, sizeof(text), kPictureEdge, &w, &h, &error).rgba.empty());
    EXPECT_EQ(error, "Die Datei ist kein lesbares PNG- oder JPEG-Bild.");
    EXPECT_TRUE(decode_picture(nullptr, 0, kPictureEdge, &w, &h, &error).rgba.empty());
    EXPECT_FALSE(error.empty());
}

TEST(FilePicture, MadeSmallerWithItsShape)
{
    const PictureRgba big = numbered(8, 4);
    const PictureRgba same = fit_rgba(big.rgba.data(), 8, 4, 8);
    EXPECT_EQ(same.width, 8);
    EXPECT_EQ(same.rgba, big.rgba);
    const PictureRgba half = fit_rgba(big.rgba.data(), 8, 4, 4);
    EXPECT_EQ(half.width, 4);
    EXPECT_EQ(half.height, 2);
    // each pixel the mean of the two by two it covers: red (0+1)/2 rounded, green (0+1)/2 rounded
    EXPECT_EQ(at(half, 0, 0), "1,1");
    EXPECT_EQ(at(half, 3, 1), "7,3");
    // a long thin one keeps at least one pixel across
    const PictureRgba line = numbered(100, 1);
    const PictureRgba thin = fit_rgba(line.rgba.data(), 100, 1, 10);
    EXPECT_EQ(thin.width, 10);
    EXPECT_EQ(thin.height, 1);
}

TEST(FilePicture, TurnedClockwise)
{
    const PictureRgba p = numbered(3, 2); // (0,0) (1,0) (2,0) / (0,1) (1,1) (2,1)
    const PictureRgba q1 = rotate_rgba(p, 1);
    EXPECT_EQ(q1.width, 2);
    EXPECT_EQ(q1.height, 3);
    // the left column, bottom up, is the top row now
    EXPECT_EQ(at(q1, 0, 0), "0,1");
    EXPECT_EQ(at(q1, 1, 0), "0,0");
    EXPECT_EQ(at(q1, 1, 2), "2,0");
    const PictureRgba q2 = rotate_rgba(p, 2);
    EXPECT_EQ(q2.width, 3);
    EXPECT_EQ(at(q2, 0, 0), "2,1");
    const PictureRgba q3 = rotate_rgba(p, 3);
    EXPECT_EQ(at(q3, 0, 0), "2,0");
    EXPECT_EQ(rotate_rgba(p, 4).rgba, p.rgba);
    EXPECT_EQ(rotate_rgba(rotate_rgba(q1, 1), 2).rgba, p.rgba);
    EXPECT_EQ(rotate_rgba(p, -1).rgba, q3.rgba);
}

TEST(FilePicture, FitAndHowFarItMoves)
{
    // larger than the box: as large as fits; smaller: its own pixels, not blown up
    EXPECT_FLOAT_EQ(picture_fit(1000.0f, 500.0f, 2000, 500), 0.5f);
    EXPECT_FLOAT_EQ(picture_fit(1000.0f, 500.0f, 400, 1000), 0.5f);
    EXPECT_FLOAT_EQ(picture_fit(1000.0f, 500.0f, 200, 100), 1.0f);
    EXPECT_FLOAT_EQ(picture_pan_limit(1000.0f, 800.0f), 0.0f);
    EXPECT_FLOAT_EQ(picture_pan_limit(1000.0f, 1600.0f), 300.0f);
}

TEST(FilePicture, HandedOverOnceAndLetGo)
{
    FilePicture pics;
    std::vector<std::uint32_t> made;
    std::vector<std::uint32_t> gone;
    std::uint32_t next = 7;
    const auto create = [&](std::uint32_t reuse, int, int, const std::uint8_t *)
    {
        if (reuse != 0)
            return reuse;
        made.push_back(next);
        return next++;
    };
    const auto destroy = [&](std::uint32_t t) { gone.push_back(t); };

    // nothing asked for: nothing kept, nothing delivered
    pics.keep("/a.png", std::make_shared<PictureRgba>(numbered(4, 2)));
    EXPECT_EQ(pics.original("/a.png"), nullptr);
    pics.deliver("/a.png", 0, numbered(4, 2));
    pics.upload_pending(create, destroy);
    EXPECT_TRUE(made.empty());

    pics.want("/a.png", 0);
    EXPECT_TRUE(pics.wanted("/a.png", 0));
    EXPECT_FALSE(pics.wanted("/a.png", 1));
    pics.keep("/a.png", std::make_shared<PictureRgba>(numbered(4, 2)));
    ASSERT_NE(pics.original("/a.png"), nullptr);
    pics.deliver("/a.png", 0, numbered(4, 2));
    pics.upload_pending(create, destroy);
    PictureShown s = pics.shown();
    EXPECT_EQ(s.path, "/a.png");
    EXPECT_EQ(s.texture, 7u);
    EXPECT_EQ(s.width, 4);

    // a turn: the same texture, the new shape; a late answer for the old turn is let go
    pics.want("/a.png", 1);
    pics.deliver("/a.png", 0, numbered(4, 2));
    pics.deliver("/a.png", 1, rotate_rgba(numbered(4, 2), 1));
    pics.upload_pending(create, destroy);
    s = pics.shown();
    EXPECT_EQ(s.texture, 7u);
    EXPECT_EQ(s.quarters, 1);
    EXPECT_EQ(s.width, 2);
    EXPECT_EQ(made.size(), 1u);

    // closed: the texture goes at the next upload, nothing is kept
    pics.drop();
    EXPECT_TRUE(pics.shown().path.empty());
    EXPECT_EQ(pics.original("/a.png"), nullptr);
    pics.upload_pending(create, destroy);
    ASSERT_EQ(gone.size(), 1u);
    EXPECT_EQ(gone[0], 7u);
    EXPECT_EQ(pics.shown().texture, 0u);
}

} // namespace
} // namespace hui::ps5cc
