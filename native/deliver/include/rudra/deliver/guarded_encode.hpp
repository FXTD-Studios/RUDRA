#pragma once
#include "rudra/platform/result.hpp"
#include <atomic>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace rudra::g03 {
// Available only in experimental G03 builds.
Result<void> encode(std::vector<std::string>& cmd,const std::filesystem::path& spool,
                           bool hlg,bool dark,bool aac,int width,int height,int total,
                    const std::set<int>& cuts,const std::atomic<bool>* cancel);
} // namespace rudra::g03
