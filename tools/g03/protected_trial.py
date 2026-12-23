"""G03 amendment 24. Protect spatially coherent changes and isolated flashes."""
import argparse
from pathlib import Path

import cv2
import numpy as np
from consensus_trial import run


def correct(window,fmt,*,wide=False,protect=None,size=None,spatial=False):
    temporal_only = spatial == "temporal_guard"
    if temporal_only:
        spatial = "uniform"
    large = spatial in ("large","dark","denoise","volume","soft","taper")
    quiet_guard = {"taper":1,"soft":1,"volume":1,"denoise":1,"dark":1,"large":1,"quiet":3,"anyquiet":1,"twoquiet":2,"localquiet":1,"pqguard":1,"uniform":1}.get(spatial,0)
    if quiet_guard:
        spatial_guard = spatial
        spatial = "pq" if spatial_guard=="pqguard" else "broad"
    if len(window) not in (5,9):
        raise ValueError("Expected a centered five- or nine-frame window")
    center = len(window)//2
    current = window[center]
    w,h = size or (W,H)
    pixels = w*h
    frame = current[:pixels].reshape(h,w)
    high,cap = (150,5) if fmt == "hlg" else (230,5)
    if large:
        cap = 10
    side = 7 if wide else 3
    kernel = np.ones((side,side),np.uint8)
    majority = 25 if wide else 5
    total = frame.astype(np.int32)
    count = np.ones(frame.shape,np.uint8)
    if spatial:
        differences = np.zeros(frame.shape,np.uint8)
    for offset in (-2,-1,1,2,-4,-3,3,4):
        if offset == -4:
            if center == 2:
                break
            near_total,near_count = total.copy(),count.copy()
        j = center+offset
        other = window[j][:pixels].reshape(frame.shape)
        diff = cv2.absdiff(frame,other)
        use = (diff <= cap) & (other > 64) & (cv2.blur(diff,(5,5)) <= cap)
        # A coherent change is not noise. Include a pixel only when its
        # local neighbourhood also contains changes in the opposite direction.
        delta = frame.astype(np.int16)-other.astype(np.int16)
        sign = np.sign(delta)
        balance = cv2.boxFilter(sign,-1,(side,side),normalize=False)
        opposite = cv2.dilate(-sign,kernel)
        positive = cv2.dilate(sign,kernel)
        safe = ((sign == 0) | ((sign > 0) & (opposite > 0) & (balance < majority)) |
                ((sign < 0) & (positive > 0) & (balance > -majority)))
        if protect is not None:
            use &= ~protect(delta)
        use &= safe
        if spatial:
            differences += use & (diff > 0)
        total += other*use
        count += use
    out = current.copy()
    avg = ((total+count//2)//count).astype(np.uint16)
    use = (frame > 64) & (frame < high) & (count >= 4)
    if center == 4:
        deep = frame < 110
        use &= (near_count >= 4) & (~deep | (count >= 7))
        near = ((near_total+near_count//2)//near_count).astype(np.uint16)
        avg = np.where(deep,avg,near)
    if temporal_only:
        footprint = np.ones((5,5),np.uint8)
    elif spatial:
        footprint = np.ones((5,5),np.uint8)
        low = cv2.erode(frame,footprint)
        high_local = cv2.dilate(frame,footprint)
        span,limit = (18,3) if spatial == "expanded" else (10,2)
        flat = (low > 64) & (high_local-low <= span)
        if spatial in ("guarded","expanded"):
            flat &= differences >= 2
        spatial_avg = cv2.blur(avg,(5,5))
        if spatial in ("deep","area","broad","pq"):
            deep = frame < (160 if spatial == "pq" else 110)
            if large:
                deep = frame < (145 if fmt == "hlg" else 220)
            shape = (9,9) if spatial in ("broad","pq") else (7,7)
            area = np.ones(shape,np.uint8)
            bottom = cv2.erode(frame,area)
            quiet = (bottom > 64) & (cv2.dilate(frame,area)-bottom <= (16 if spatial in ("broad","pq") else 12))
            if large:
                quiet = (bottom > 64) & (cv2.dilate(frame,area)-bottom <= 32)
            active = differences > 0
            if spatial in ("area","broad","pq"):
                activity = cv2.boxFilter(differences,cv2.CV_16U,shape,normalize=False)
                active |= activity >= 16
            flat = np.where(deep,quiet & active,flat & (differences >= 2))
            values = cv2.boxFilter(total,-1,shape,normalize=False)
            weights = cv2.boxFilter(count,cv2.CV_16U,shape,normalize=False)
            pooled = ((values+weights//2)//weights).astype(np.uint16)
            spatial_avg = np.where(deep,pooled,spatial_avg)
            limit = np.where(deep,6 if large else 3,2).astype(np.int32)
            use |= (frame > 64) & deep & flat & (count >= (2 if spatial in ("broad","pq") else 3))
        if spatial == "pooled":
            deep = frame < 100
            flat &= differences >= np.where(deep,1,2).astype(np.uint8)
            # Sum only accepted temporal samples. Round once after pooling.
            values = cv2.boxFilter(total,-1,(5,5),normalize=False)
            weights = cv2.boxFilter(count,cv2.CV_16U,(5,5),normalize=False)
            pooled = ((values+weights//2)//weights).astype(np.uint16)
            spatial_avg = np.where(deep,pooled,spatial_avg)
        limited = np.clip(spatial_avg,frame.astype(np.int32)-limit,frame.astype(np.int32)+limit)
        avg = np.where(flat,limited,avg).astype(np.uint16)
    if quiet_guard:
        # Preserve low-amplitude texture when most frames have a local
        # spread within two codes. A transient cannot veto its own guard.
        quiet_frames = np.zeros(frame.shape,np.uint8)
        for data in window:
            plane = data[:pixels].reshape(h,w)
            quiet_frames += cv2.dilate(plane,footprint)-cv2.erode(plane,footprint) <= 2
        if spatial_guard in ("localquiet","pqguard"):
            quiet_frames = cv2.medianBlur(quiet_frames,5)
        if spatial_guard in ("uniform","large","dark","denoise","volume","soft","taper"):
            support = cv2.boxFilter((quiet_frames>0).astype(np.uint8),cv2.CV_16U,(9,9),normalize=False)
            quiet_frames = (support >= 65).astype(np.uint8)
        if spatial_guard in ("dark","denoise","soft"):
            high,span,need,side,clip = (100,18,48,5,3) if spatial_guard == "dark" else (104,24,12,7,4)
            if spatial_guard == "soft":
                high,span,need,side,clip = 110,28,4,11,5
            noisy = (frame > 64) & (frame < high) & (high_local-low <= span) & (activity >= need)
            if spatial_guard != "soft":
                noisy &= low > 64
            # Stabilize the transition between pooled and preserved samples.
            revised = np.where(use,avg,frame)
            smoothed = cv2.blur(revised,(side,side))
            base = revised.astype(np.int32)
            avg = np.where(noisy,np.clip(smoothed,base-clip,base+clip),avg).astype(np.uint16)
            use |= noisy
        if spatial_guard == "volume":
            # Estimate low-frequency luminance change before averaging across time.
            sums = np.zeros(frame.shape,np.int32)
            lo = np.full(frame.shape,65535,np.uint16)
            hi = np.zeros(frame.shape,np.uint16)
            for data in window:
                local = cv2.boxFilter(data[:pixels].reshape(h,w),cv2.CV_16U,(7,7),normalize=False)
                np.minimum(lo,local,out=lo)
                np.maximum(hi,local,out=hi)
                sums += local
            smooth = (frame>64) & (frame<104) & (low>64) & (high_local-low<=20)
            smooth &= (activity>=12) & (hi-lo<=3*49)
            base = frame.astype(np.int32)
            value = np.clip((sums+122)//245,base-4,base+4)
            avg = np.where(smooth,value,avg).astype(np.uint16)
            use |= smooth
        if spatial_guard == "taper":
            revised = np.where(use,avg,frame)
            smoothed = cv2.blur(revised,(7,7)).astype(np.int32)
            base = frame.astype(np.int32)
            # Fade the correction continuously at the top of the shadow band.
            weight = np.clip(176-base,0,76)
            delta = np.clip(smoothed-base,-4,4)
            value = base + np.sign(delta)*((np.abs(delta)*weight+38)//76)
            active = (frame>64) & (frame<176) & (activity>=4) & (high_local-low<=24)
            avg = np.where(active,value,avg).astype(np.uint16)
            use |= active
        use &= quiet_frames < quiet_guard
    out[:pixels] = np.where(use,avg,frame).ravel()
    return out,int(np.count_nonzero(out[:pixels] != current[:pixels]))


H,W = 1080,1920
N = H*W


def wider(window,fmt):
    return correct(window,fmt,wide=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    parser.add_argument("--wide",action="store_true",help="Run amendment 26 using a 7x7 footprint")
    args = parser.parse_args()
    for fmt in ("hlg","hdr10"):
        if args.wide:
            run(args.root.resolve(),fmt,wider,"wide26")
        else:
            run(args.root.resolve(),fmt,correct,"protected24")
