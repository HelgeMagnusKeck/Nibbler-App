#pragma once

#include <algorithm>
#include <cmath>

namespace nibbler {

// The plain geometry the toolkit lays out and draws with: points, sizes
// and rectangles, in whole logical units and in floating point. An integer
// rect's right() is the last column inside it (x + width - 1), and its
// bottom() the last row; a floating-point one's are its far edges.

struct Point {
    int x = 0;
    int y = 0;
    Point() = default;
    Point(int x_, int y_) : x(x_), y(y_) {}
    Point operator+(const Point& o) const { return { x + o.x, y + o.y }; }
    Point operator-(const Point& o) const { return { x - o.x, y - o.y }; }
    bool operator==(const Point& o) const { return x == o.x && y == o.y; }
    bool operator!=(const Point& o) const { return !(*this == o); }
    int manhattanLength() const { return std::abs(x) + std::abs(y); }
};

struct PointF {
    float x = 0;
    float y = 0;
    PointF() = default;
    PointF(float x_, float y_) : x(x_), y(y_) {}
    PointF(const Point& p) : x(static_cast<float>(p.x)), y(static_cast<float>(p.y)) {}
    PointF operator+(const PointF& o) const { return { x + o.x, y + o.y }; }
    PointF operator-(const PointF& o) const { return { x - o.x, y - o.y }; }
    PointF operator*(float s) const { return { x * s, y * s }; }
};

struct Size {
    int width = 0;
    int height = 0;
    Size() = default;
    constexpr Size(int w, int h) : width(w), height(h) {}
    bool isValid() const { return width >= 0 && height >= 0; }
    bool isEmpty() const { return width <= 0 || height <= 0; }
    bool operator==(const Size& o) const { return width == o.width && height == o.height; }
    bool operator!=(const Size& o) const { return !(*this == o); }
    Size expandedTo(const Size& o) const { return { std::max(width, o.width), std::max(height, o.height) }; }
};

struct Rect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;

    Rect() = default;
    Rect(int x_, int y_, int w, int h) : x(x_), y(y_), width(w), height(h) {}
    Rect(const Point& topLeft, const Size& size)
        : x(topLeft.x), y(topLeft.y), width(size.width), height(size.height) {}

    int left() const { return x; }
    int top() const { return y; }
    int right() const { return x + width - 1; }
    int bottom() const { return y + height - 1; }
    Point topLeft() const { return { x, y }; }
    Point center() const { return { x + width / 2, y + height / 2 }; }
    Size size() const { return { width, height }; }
    bool isEmpty() const { return width <= 0 || height <= 0; }
    bool isValid() const { return width > 0 && height > 0; }

    bool contains(const Point& p) const
    {
        return p.x >= x && p.x < x + width && p.y >= y && p.y < y + height;
    }
    bool contains(int px, int py) const { return contains(Point(px, py)); }
    bool intersects(const Rect& o) const
    {
        return x < o.x + o.width && o.x < x + width && y < o.y + o.height && o.y < y + height;
    }

    Rect adjusted(int dx1, int dy1, int dx2, int dy2) const
    {
        return { x + dx1, y + dy1, width + dx2 - dx1, height + dy2 - dy1 };
    }
    Rect translated(int dx, int dy) const { return { x + dx, y + dy, width, height }; }

    void setLeft(int l) { width += x - l; x = l; }
    void setTop(int t) { height += y - t; y = t; }
    void setRight(int r) { width = r - x + 1; }
    void setBottom(int b) { height = b - y + 1; }
    void setWidth(int w) { width = w; }
    void setHeight(int h) { height = h; }

    bool operator==(const Rect& o) const
    {
        return x == o.x && y == o.y && width == o.width && height == o.height;
    }
    bool operator!=(const Rect& o) const { return !(*this == o); }
};

struct RectF {
    float x = 0;
    float y = 0;
    float width = 0;
    float height = 0;

    RectF() = default;
    RectF(float x_, float y_, float w, float h) : x(x_), y(y_), width(w), height(h) {}
    RectF(const Rect& r)
        : x(static_cast<float>(r.x)), y(static_cast<float>(r.y)),
          width(static_cast<float>(r.width)), height(static_cast<float>(r.height)) {}

    float left() const { return x; }
    float top() const { return y; }
    float right() const { return x + width; }
    float bottom() const { return y + height; }
    PointF center() const { return { x + width / 2.0f, y + height / 2.0f }; }
    bool isEmpty() const { return width <= 0 || height <= 0; }
    bool contains(const PointF& p) const
    {
        return p.x >= x && p.x < x + width && p.y >= y && p.y < y + height;
    }

    RectF adjusted(float dx1, float dy1, float dx2, float dy2) const
    {
        return { x + dx1, y + dy1, width + dx2 - dx1, height + dy2 - dy1 };
    }
    RectF translated(float dx, float dy) const { return { x + dx, y + dy, width, height }; }
};

struct Margins {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
    Margins() = default;
    Margins(int l, int t, int r, int b) : left(l), top(t), right(r), bottom(b) {}
};

} // namespace nibbler
