#pragma once
#include "rudra/platform/result.hpp"
#include <atomic>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace rudra::g03 {
// A single matrix applies to the whole bitstream. Reserve the fine UHD
// matrix for consistently dark HLG masters. MaxFALL covers every frame.
inline bool dark_matrix(bool hlg, int width, int max_fall) {
    return hlg && width == 3840 && max_fall > 0 && max_fall <= 5;
}

Result<void> encode(std::vector<std::string>& cmd,const std::filesystem::path& spool,
                           bool hlg,bool dark,bool aac,int width,int height,int total,
                    const std::set<int>& cuts,const std::atomic<bool>* cancel);
} // namespace rudra::g03
