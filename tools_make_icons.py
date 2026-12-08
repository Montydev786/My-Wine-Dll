import struct, math
from PIL import Image, ImageDraw

S=512
def new(): return Image.new("RGBA",(S,S),(0,0,0,0))

def circle_base(color):
    im=new(); d=ImageDraw.Draw(im)
    d.ellipse((40,40,S-40,S-40),fill=color); return im,d

def err():
    im,d=circle_base((209,52,56,255))
    w=48
    d.line((170,170,342,342),fill=(255,255,255,255),width=w)
    d.line((342,170,170,342),fill=(255,255,255,255),width=w)
    for p in ((170,170),(342,342),(342,170),(170,342)): d.ellipse((p[0]-w//2,p[1]-w//2,p[0]+w//2,p[1]+w//2),fill=(255,255,255,255))
    return im

def info():
    im,d=circle_base((0,120,212,255))
    d.ellipse((226,120,286,180),fill="white")
    d.rounded_rectangle((226,215,286,395),radius=20,fill="white")
    return im

def ques():
    im,d=circle_base((0,120,212,255))
    d.arc((170,110,342,282),start=180,end=440,fill="white",width=44)
    d.line((300,250,256,310),fill="white",width=44)
    d.rounded_rectangle((256-22,300,256+22,340),radius=10,fill="white")
    d.ellipse((226,368,286,428),fill="white")
    return im

def warn():
    im=new(); d=ImageDraw.Draw(im)
    pts=[(256,50),(S-30,S-60),(30,S-60)]
    d.polygon(pts,fill=(252,185,0,255))
    d.line(pts+[pts[0]],fill=(252,185,0,255),width=40,joint="curve")
    d.rounded_rectangle((226,190,286,340),radius=22,fill=(40,40,40,255))
    d.ellipse((226,365,286,425),fill=(40,40,40,255))
    return im

def shield():
    im=new(); d=ImageDraw.Draw(im)
    pts=[(256,40),(450,110),(450,260),(256,470),(62,260),(62,110)]
    d.polygon(pts,fill=(0,120,212,255))
    d.polygon([(256,40),(450,110),(450,260),(256,470)],fill=(0,103,184,255))
    d.line([(160,250),(235,325),(360,185)],fill="white",width=44,joint="curve")
    return im

def app():
    im=new(); d=ImageDraw.Draw(im)
    d.rounded_rectangle((40,70,S-40,S-70),radius=48,fill=(255,255,255,255),outline=(150,150,150,255),width=14)
    d.rounded_rectangle((40,70,S-40,190),radius=48,fill=(0,120,212,255))
    d.rectangle((40,140,S-40,190),fill=(0,120,212,255))
    for i,x in enumerate((372,330,288)): d.ellipse((x,108,x+26,134),fill="white")
    d.rounded_rectangle((90,240,260,290),radius=12,fill=(200,200,200,255))
    d.rounded_rectangle((90,320,420,370),radius=12,fill=(225,225,225,255))
    return im

def ico_bytes(im, sizes):
    entries=[]; blobs=[]
    for sz in sizes:
        t=im.resize((sz,sz),Image.LANCZOS)
        px=t.load()
        rows=[]
        for y in range(sz-1,-1,-1):
            row=b''
            for x in range(sz):
                r,g,b,a=px[x,y]; row+=bytes((b,g,r,a))
            rows.append(row)
        xor=b''.join(rows)
        mrow=((sz+31)//32)*4
        andm=b'\x00'*(mrow*sz)
        hdr=struct.pack("<IiiHHIIiiII",40,sz,sz*2,1,32,0,len(xor)+len(andm),0,0,0,0)
        blobs.append(hdr+xor+andm)
    off=6+16*len(sizes); out=struct.pack("<HHH",0,1,len(sizes)); data=b''
    for sz,bl in zip(sizes,blobs):
        out+=struct.pack("<BBBBHHII",sz if sz<256 else 0,sz if sz<256 else 0,0,0,1,32,len(bl),off+len(data)); data+=bl
    return out+data

import os
dst="/home/claude/repo/src_user32/resources/"
for name,fn,sizes in [("oic_hand.ico",err,[32,16]),("oic_note.ico",info,[32,16]),("oic_ques.ico",ques,[32,16]),
                      ("oic_bang.ico",warn,[32,16]),("oic_shield.ico",shield,[48,32,24,16]),("oic_sample.ico",app,[48,32,24,16])]:
    open(dst+name,"wb").write(ico_bytes(fn(),sizes))
# contact sheet for checking
sheet=Image.new("RGBA",(6*136,136),(240,240,240,255))
for i,f in enumerate((err,info,ques,warn,shield,app)):
    t=f().resize((128,128),Image.LANCZOS); sheet.paste(t,(i*136+4,4),t)
sheet.save("/tmp/icons_preview.png")
