// G03 development pipeline. Excluded from normal CLI and desktop builds.
#pragma once
#include "guarded_filter.hpp"
#include "rudra/deliver/video_encode.hpp"
#include "rudra/platform/process.hpp"
#include "rudra/video/convert.hpp"
#include <fstream>
#include <set>
#include <stdexcept>

namespace rudra::g03 {

inline bool write_matrices(const std::filesystem::path& path,bool uhd) {
    std::ofstream file(path);
    for (int side : {4,8,16,32}) {
        for (auto prediction : {"INTRA","INTER"}) {
            for (std::string plane : {"LUMA","CHROMAU","CHROMAV"}) {
                if (side==32 && plane!="LUMA") continue;
                const auto n=std::to_string(side);
                const std::string key=prediction+n+"X"+n+"_"+plane;
                const int value=side==4 && plane=="LUMA" ?
                    (uhd ? 9 : std::string(prediction)=="INTRA" ? 4 : 5) : 16;
                file<<key<<" =\n";
                for (int y=0;y<std::min(side,8);++y) {
                    for (int x=0;x<std::min(side,8);++x) file<<value<<",";
                    file<<"\n";
                }
                if (side>=16) file<<key<<"_DC =\n"<<value<<",\n";
            }
        }
    }
    file.close();
    return bool(file);
}

inline Result<void> encode(std::vector<std::string>& cmd,const std::filesystem::path& spool,
                           const VideoConvertArgs& args,int width,int height,int total,
                           const std::set<int>& cuts,const std::atomic<bool>* cancel) try {
    const bool uhd=width==3840, hlg=args.format=="hlg", dark=args.guarded_hevc=="g03-dark";
    const bool fine=hlg && (!uhd || dark);
    const auto mode=hlg ? (dark ? Profile::HlgUhd : Profile::HlgHd)
                        : (uhd ? Profile::PqUhd : Profile::PqHd);
    auto option=[&](const std::string& flag) -> std::string& {
        auto pos=std::find(cmd.begin(),cmd.end(),flag);
        if (pos==cmd.end() || pos+1==cmd.end()) throw std::runtime_error("Missing "+flag);
        return *(pos+1);
    };
    const std::vector<std::string> read={cmd.front(),"-v","error","-xerror","-nostdin",
        "-framerate",option("-framerate"),"-i",option("-i"),"-vf",option("-vf"),
        "-fps_mode","passthrough","-pix_fmt","yuv420p10le","-f","rawvideo","pipe:1"};
    option("-i")="pipe:0";
    option("-vf")="setparams=range=limited:color_primaries=bt2020:color_trc="+option("-color_trc")+":colorspace=bt2020nc";
    option("-preset")="medium";
    option("-crf")=fine ? (dark ? "0" : "2") : (uhd && !hlg ? "0" : "4");
    std::string& params=option("-x265-params");
    params+=dark ? ":vbv-maxrate=145000:vbv-bufsize=30000:level-idc=5.1" :
            uhd ? ":vbv-maxrate=120000:vbv-bufsize=32000:level-idc=5.1" :
                  ":vbv-maxrate=38000:vbv-bufsize=10000:level-idc=4.1";
    params+=":high-tier=1:pools=6";
    if (dark) params+=":frame-threads=1:wpp=0";
    if (fine) {
        const auto matrix=spool/"guarded.txt";
        if (!write_matrices(matrix,uhd)) return make_error(ErrorCode::IoError,"Cannot write G03 matrix");
        params+=":max-tu-size=4:tskip=1:psy-rd=0:psy-rdoq=0:rdoq-level=0:sao=0:deblock=6,6"
                ":aq-mode=0:cutree=0:scaling-list="+x265_param_path(matrix);
    }
    // The global noauto switch blocks the resampler needed for PCM to AAC.
    // The raw video input and HEVC output already share the same pixel format.
    if (args.audio!="aac") cmd.insert(cmd.begin()+1,"-noauto_conversion_filters");
    cmd.insert(std::find(cmd.begin(),cmd.end(),"-framerate"),
        {"-f","rawvideo","-pix_fmt","yuv420p10le",
         "-video_size",std::to_string(width)+"x"+std::to_string(height)});
    auto reader=Process::start(read,spool/"guard-read.log");
    if (!reader) return reader.error();
    auto writer=Process::start_writer(cmd,spool/"guard-write.log");
    if (!writer) return writer.error();
    std::deque<Y> frames;
    std::deque<Previous> history;
    const size_t bytes=static_cast<size_t>(width)*height*3;
    int written=0;
    auto send=[&](const Y& image) {
        if (!(*writer)->write({image.data,bytes})) throw std::runtime_error("HEVC input closed");
        ++written;
    };
    auto flush=[&] {
        // The first two frames were sent immediately. Only the unprocessed tail remains.
        for (size_t i=std::max<size_t>(4,frames.size())-2;i<frames.size();++i) send(frames[i]);
        frames.clear();
        history.clear();
    };
    for (int i=0;i<total;++i) {
        if (cancel && cancel->load()) return make_error(ErrorCode::Cancelled,"Cancelled");
        if (cuts.count(i)) flush();
        Y frame(height+height/2,width);
        if ((*reader)->read({frame.data,bytes})!=bytes)
            return make_error(ErrorCode::IoError,"Incomplete G03 input",std::to_string(i));
        if (frames.size()==5) frames.pop_front();
        frames.push_back(frame);
        if (frames.size()<=2) send(frame);
        if (frames.size()==5) send(filter(frames,height,mode,history));
    }
    flush();
    (*writer)->close_input();
    uint8_t extra;
    if (written!=total || (*reader)->read({&extra,1}) || (*reader)->wait()!=0 || (*writer)->wait()!=0)
        return make_error(ErrorCode::IoError,"G03 frame count or encoder failure");
    return {};
} catch (const std::exception& e) {
    return make_error(ErrorCode::IoError,"G03 encode failed",e.what());
}

} // namespace rudra::g03
