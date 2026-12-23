// Standalone oracle comparison for trials 55 and 63. One contiguous shot per invocation.
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <string>
#include <stdexcept>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "../../../native/deliver/src/guarded_filter.hpp"
using namespace rudra::g03;

namespace {
void emit(const Y& image) {
    if (std::fwrite(image.data,2,image.total(),stdout)!=image.total())
        throw std::runtime_error("Short output");
}
}

int main(int argc,char** argv) try {
    if (argc!=3 && argc!=4) return 2;
    const std::string name=argc==4 ? argv[3] : "hlg";
    Profile mode;
    if (name=="hdr10") mode=Profile::PqUhd;
    else if (name=="pq-hd") mode=Profile::PqHd;
    else if (name=="hlg") mode=Profile::HlgHd;
    else if (name=="hlg-uhd") mode=Profile::HlgUhd;
    else return 2;
    std::deque<Previous> history;
    int w=std::stoi(argv[1]),h=std::stoi(argv[2]);
    if (w<2 || h<2 || w>8192 || h>8192 || w%2 || h%2) return 2;
#ifdef _WIN32
    _setmode(_fileno(stdin),_O_BINARY);
    _setmode(_fileno(stdout),_O_BINARY);
#endif
    std::deque<Y> frames;
    for (;;) {
        Y frame(h+h/2,w);
        const size_t bytes=frame.total()*2;
        auto n=std::fread(frame.data,1,bytes,stdin);
        if (!n && std::feof(stdin)) break;
        if (n!=bytes) return 3;
        if (frames.size()==5) frames.pop_front();
        frames.push_back(frame);
        if (frames.size()<=2) emit(frame);
        if (frames.size()==5) emit(filter(frames,h,mode,history));
    }
    for (size_t i=std::max<size_t>(4,frames.size())-2;i<frames.size();++i) emit(frames[i]);
    return std::fflush(stdout)==0 ? 0 : 4;
} catch (const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
