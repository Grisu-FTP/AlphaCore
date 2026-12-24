#pragma once

// **A picture the GPU can draw from**, as everything two-dimensional knows it. The port's
// texture class is one (`platform/*/gpu`), and hands out a function that makes them for
// the screens here, which own a few.

#include "core/util/types.hpp"

#include <memory>

namespace mc::gui {

class Sheet {
public:
    Sheet() = default;
    virtual ~Sheet() = default;
    Sheet(const Sheet&) = delete;
    Sheet& operator=(const Sheet&) = delete;

    virtual bool create(int width, int height) = 0;
    virtual void destroy() = 0;
    // Tightly packed RGBA bytes, top row first.
    virtual void upload(const u8* rgba) = 0;
    // A pointer to row `y` for writing in place; call `flush` afterwards.
    virtual u8* row(int y) = 0;
    virtual void flush() = 0;
    virtual bool valid() const = 0;
    virtual int width() const = 0;
    virtual int height() const = 0;
};

using MakeSheet = std::unique_ptr<Sheet> (*)();

// One that a screen owns, made on `create`.
class OwnedSheet {
public:
    bool create(MakeSheet make, int width, int height)
    {
        if (sheet_ == nullptr) {
            sheet_ = make();
        }
        return sheet_ != nullptr && sheet_->create(width, height);
    }
    void destroy() { sheet_.reset(); }
    bool valid() const { return sheet_ != nullptr && sheet_->valid(); }
    void upload(const u8* rgba) { sheet_->upload(rgba); }
    u8* row(int y) { return sheet_->row(y); }
    void flush() { sheet_->flush(); }
    int width() const { return valid() ? sheet_->width() : 0; }
    int height() const { return valid() ? sheet_->height() : 0; }
    // Null before `create`.
    const Sheet* get() const { return sheet_.get(); }

private:
    std::unique_ptr<Sheet> sheet_;
};

}  // namespace mc::gui
