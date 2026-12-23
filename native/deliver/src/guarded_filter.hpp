// Experimental G03 luma filter. All frames belong to the same shot.
#pragma once
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <cstdint>
#include <deque>

namespace rudra::g03 {
using Y = cv::Mat_<uint16_t>;
using Mask = cv::Mat_<uint8_t>;
using Signed = cv::Mat_<int16_t>;
using Sum = cv::Mat_<int>;

template<class T, class U>
void box(const cv::Mat_<T>& src, cv::Mat_<U>& dst, int side) {
    cv::boxFilter(src, dst, cv::traits::Depth<U>::value, {side,side}, {-1,-1}, false);
}

inline Mask coherent(const Signed& delta) {
    Mask guard(delta.size(), uint8_t(0));
    for (int y=1; y<delta.rows; ++y) {
        for (int x=1; x<delta.cols; ++x) {
            const int v = delta(y,x);
            if (v && v==delta(y-1,x) && v==delta(y,x-1) && v==delta(y-1,x-1))
                guard(y,x)=guard(y-1,x)=guard(y,x-1)=guard(y-1,x-1)=1;
        }
    }
    return guard;
}

enum class Profile { HlgHd, PqHd, HlgUhd, PqUhd };

struct Previous { Y y; Mask edited; };

inline Y filter(const std::deque<Y>& frames, int h, Profile mode, std::deque<Previous>& history) {
    const bool soft=mode==Profile::HlgUhd;
    const bool large=soft || mode==Profile::PqUhd;
    const bool pq=mode==Profile::PqHd || mode==Profile::PqUhd;
    const int cap=large ? 10 : 5;
    const auto luma = [h](const Y& f) { return Y(f.rowRange(0,h).clone()); };
    // Keep image operations isolated from the chroma rows in the same buffer.
    const Y a = luma(frames[2]);
    const auto size = a.size();
    Mask count(size,uint8_t(1)), changes(size,uint8_t(0)), quiet(size,uint8_t(0));
    Sum total;
    a.convertTo(total,CV_32S);
    const auto kernel = [](int n) { return cv::getStructuringElement(cv::MORPH_RECT,{n,n}); };
    const auto k5=kernel(5), k7=kernel(7), k9=kernel(9);
    Y lo5,hi5;
    for (int t=0;t<5;++t) {
        const Y b = luma(frames[t]);
        Y lo,hi;
        cv::erode(b,lo,k5);
        cv::dilate(b,hi,k5);
        quiet.setTo(1,hi-lo<=2);
        if (t==2) { lo5=lo; hi5=hi; continue; }
        Signed d,sign(size),balance,minimum,maximum;
        cv::subtract(a,b,d,cv::noArray(),CV_16S);
        const Mask guard=coherent(d);
        for (int i=0;i<h*a.cols;++i)
            sign(i)=(d(i)>0)-(d(i)<0);
        box(sign,balance,7);
        cv::erode(sign,minimum,k7);
        cv::dilate(sign,maximum,k7);
        Y diff,mean;
        cv::absdiff(a,b,diff);
        cv::blur(diff,mean,{5,5});
        for (int i=0;i<h*a.cols;++i) {
            if (b(i)<=64 || diff(i)>cap || mean(i)>cap || guard(i)) continue;
            if (d(i)>0 && (minimum(i)>=0 || balance(i)>=25)) continue;
            if (d(i)<0 && (maximum(i)<=0 || balance(i)<=-25)) continue;
            total(i)+=b(i);
            ++count(i);
            changes(i)+=diff(i)>0;
        }
    }
    Y average(size),mean5,lo9,hi9,weights,activity,support;
    for (int i=0;i<h*a.cols;++i)
        average(i)=static_cast<uint16_t>((total(i)+count(i)/2)/count(i));
    cv::blur(average,mean5,{5,5});
    cv::erode(a,lo9,k9);
    cv::dilate(a,hi9,k9);
    Sum pooled;
    box(total,pooled,9);
    box(count,weights,9);
    box(changes,activity,9);
    box(quiet,support,9);
    Y result=frames[2].clone();
    for (int i=0;i<h*a.cols;++i) {
        const int v=a(i);
        if (v<=64 || v>=(pq ? 230 : 150)) continue;
        if (mode==Profile::PqHd) {
            if (count(i)>=4) result(i)=average(i);
            continue;
        }
        const bool deep=v<(soft ? 145 : pq ? 220 : 110);
        const bool flat=deep ? lo9(i)>64 && hi9(i)-lo9(i)<=(large ? 32 : 16) && (changes(i)||activity(i)>=16)
                             : lo5(i)>64 && hi5(i)-lo5(i)<=10 && changes(i)>=2;
        if (count(i)<4 && !(deep && flat && count(i)>=2)) continue;
        const int proposed=deep ? (pooled(i)+weights(i)/2)/weights(i) : mean5(i);
        const int limit=deep ? (large ? 6 : 3) : 2;
        result(i)=flat ? static_cast<uint16_t>(std::clamp(proposed,v-limit,v+limit)) : average(i);
    }

    if (soft) {
        Y mean11;
        cv::blur(luma(result),mean11,{11,11});
        for (int i=0;i<h*a.cols;++i) {
            if (a(i)<=64 || a(i)>=110 || hi5(i)-lo5(i)>28 || activity(i)<4) continue;
            result(i)=static_cast<uint16_t>(std::clamp<int>(mean11(i),result(i)-5,result(i)+5));
        }
    }
    for (int i=0;i<h*a.cols;++i)
        if (support(i)>=65) result(i)=a(i);
    if (soft) {
        Y now=luma(result);
        Mask changed;
        cv::compare(now,a,changed,cv::CMP_NE);
        // Always retain the unblended planes to avoid recursive smoothing.
        if (history.size()==2) {
            const auto& prev=history[1];
            const auto& first=history[0];
            for (int i=0;i<h*a.cols;++i) {
                if (!(changed(i)||prev.edited(i)||first.edited(i))) continue;
                int x=first.y(i),y=prev.y(i),z=now(i);
                int low=std::min({x,y,z}),high=std::max({x,y,z});
                if (low>64 && high<110 && high-low<=2)
                    result(i)=static_cast<uint16_t>((x+y+z+1)/3);
            }
            history.pop_front();
        }
        history.push_back({now,changed});
    }
    return result;
}

 }  // namespace rudra::g03
