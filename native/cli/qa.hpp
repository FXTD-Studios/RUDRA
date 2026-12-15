#pragma once
#include <string>
#include <vector>
#include <filesystem>
#include "rudra/core/qa_report.hpp"

namespace rudra {
int cmd_qa(const std::vector<std::string>& args);
bool qa_paths_available(const std::filesystem::path& output);
bool verify_linear_colour(const std::vector<std::filesystem::path>& frames, const std::string& space);
int qa_saved_master(const std::filesystem::path& output, const std::string& container);
int qa_publish(const std::filesystem::path& output, const qa::ReportMeter& meter, const std::string& stage);
}
