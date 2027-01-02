#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Rebuild the Rat Dad portrait from the archived Deckboy pixel illustration.
Optional art tooling: Pillow, numpy, OpenCV. Not required to build or play.
"""
from pathlib import Path
from PIL import Image,ImageDraw
import cv2,numpy as np,hashlib,math,random
root=Path(__file__).resolve().parents[1]
src=root/'art/karasoka/rat-dad-pixel-source.png'
assert hashlib.sha256(src.read_bytes()).hexdigest()=='6e6a13c328cb604ab589f1c229b991f629c608dd7c418badcea08e7a0bac6857'
a=np.asarray(Image.open(src).convert('RGB'));r,g,b=[a[:,:,i].astype(np.int16) for i in range(3)]
mask=((r<85)&(g<155)&(b>155)&(b>g*1.35)&(b>r*1.65)).astype('uint8')
n,labels,stats,_=cv2.connectedComponentsWithStats(mask,8)
bg=set(np.concatenate([labels[0,:],labels[-1,:],labels[:,0],labels[:,-1]]).tolist());bg.discard(0)
alpha=np.where(np.isin(labels,list(bg)),0,255).astype('uint8')
im=Image.fromarray(np.dstack((a,alpha)),'RGBA').crop((55,0,1120,1230))
im.thumbnail((350,400),Image.Resampling.LANCZOS)
w,h=396,443
out=Image.new('RGBA',(w,h));p=out.load()
for y in range(h):
 for x in range(w):
  t=max(0,1-math.hypot((x-198)/255,(y-185)/285))
  p[x,y]=(int(27+28*t),int(17+16*t),int(44+39*t),255)
d=ImageDraw.Draw(out)
for rad in range(30,220,15):
 d.ellipse((198-rad,195-rad,198+rad,195+rad),outline=(75,46,88,255),width=1)
rng=random.Random(3)
for i in range(60):
 x=rng.randrange(w);y=rng.randrange(h);d.point((x,y),fill=(116,76,121,255))
out.alpha_composite(im,((w-im.width)//2,(h-im.height)//2))
out.convert('RGB').save(root/'data/karasoka/portraits/03.png')
