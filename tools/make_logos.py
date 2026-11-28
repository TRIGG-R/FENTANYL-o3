#!/usr/bin/env python3
"""Regenerates the name artwork (assets/logo_name_big.raw and logo_name_small.raw): Anton lettering with a worn, dripping look.
Usage: python3 make_logos.py /path/to/Anton-Regular.ttf [NAME]     (needs Pillow and numpy)
Output files: 2 bytes width + 2 bytes height (little endian), then width*height alpha bytes."""
import sys, struct
from PIL import Image, ImageDraw, ImageFont, ImageFilter
import numpy as np
F=sys.argv[1]; NAME=sys.argv[2] if len(sys.argv)>2 else "FENTANYL-o3"
def grunge(text, height, drips, seed=1, wear=1.0, track=0.0, scratch=0.06):
    rs=np.random.RandomState(seed)
    font=ImageFont.truetype(F, int(height*1.15))
    adv=[font.getlength(c) for c in text]; gap=track*height
    tw=int(sum(adv)+gap*(len(text)-1)); bb=font.getbbox("H"); th=bb[3]-bb[1]
    pad=int(height*0.12); W=tw+2*pad; H=th+2*pad+int(drips)
    im=Image.new('L',(W,H),0); d=ImageDraw.Draw(im); x=pad
    for c,a in zip(text,adv):
        d.text((x,pad-bb[1]),c,font=font,fill=255); x+=a+gap
    m=np.asarray(im).astype(float)/255
    n1=np.asarray(Image.fromarray((rs.rand(H,W)*255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(max(1,height/40))),dtype=float)/255
    n1=(n1-n1.min())/(n1.max()-n1.min()+1e-6)
    soft=np.asarray(Image.fromarray((m*255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(max(0.8,height/60))),dtype=float)/255
    m=(soft>0.5+(n1-0.5)*0.30*wear).astype(float)
    n2=np.asarray(Image.fromarray((rs.rand(H,W)*255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(max(0.7,height/50))),dtype=float)/255
    n2=(n2-n2.min())/(n2.max()-n2.min()+1e-6)
    m[n2>0.86]=0
    for _ in range(int(W*scratch*wear)):
        xx=rs.randint(0,W); y=rs.randint(pad,max(pad+1,H-pad-int(drips)-1)); L=rs.randint(max(2,int(height*0.12)),int(height*0.5))
        m[y:y+1,xx:min(W,xx+L)]=0
    if drips>0:
        base=int(H-int(drips))
        for xx in range(0,W,max(3,int(height/8))):
            if rs.rand()<0.5 and m[:base,xx].any():
                y0=np.where(m[:base,xx]>0)[0].max(); L=int(rs.randint(max(2,int(drips*0.15)),int(drips)))
                m[y0:min(H,y0+L), xx:xx+(1 if height<40 else 2)]=1
    return (m*255).astype(np.uint8)
def save(name,arr):
    h,w=arr.shape
    open(name,'wb').write(struct.pack('<HH',w,h)+arr.tobytes()); print(name,w,h)
big=grunge(NAME,78,26,seed=3,wear=1.0,track=0.06)
img=Image.fromarray(big); w=340; h=int(img.height*w/img.width); save('logo_name_big.raw',np.asarray(img.resize((w,h),Image.LANCZOS)))
small=grunge(NAME,21,0,seed=5,wear=0.5,track=0.16,scratch=0.03)
img=Image.fromarray(small); h2=20; w2=int(img.width*h2/img.height)
if w2>132: w2=132; h2=int(img.height*w2/img.width)
save('logo_name_small.raw',np.asarray(img.resize((w2,h2),Image.LANCZOS)))
