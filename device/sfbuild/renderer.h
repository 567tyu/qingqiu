#ifndef IMGUI_FB_RENDERER_H
#define IMGUI_FB_RENDERER_H

// Pure-CPU rasterizer for ImGui draw data into an RGBA8888 buffer.
// Supports two textures selected by cmd.TextureId: font atlas and a user image.
#include "imgui.h"
#include <vector>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <algorithm>

struct RGBATex {
    unsigned char* px = nullptr;
    int w = 0, h = 0;
};
// ImGui TextureId values we choose for our two textures
#define TEX_FONT  ((ImTextureID)0x1)
#define TEX_IMAGE ((ImTextureID)0x2)

struct Raster {
    unsigned char* buf = nullptr;
    int w = 0, h = 0, stride_px = 0;
    RGBATex font, image;
    // remote image (downloaded from the backend) overrides `image` when set
    RGBATex remote;
    std::atomic<bool> use_remote{false};

    std::atomic<float> touch_x{0}, touch_y{0};
    std::atomic<bool> touch_down{false}, exit_requested{false};

    void SetBuffer(unsigned char* b,int width,int height,int stride){ buf=b; w=width; h=height; stride_px=stride; }
    void Clear(){ if(!buf) return; size_t row=(size_t)w*4; for(int y=0;y<h;++y) memset(buf+(size_t)y*stride_px*4,0,row); }

    unsigned int Read(int x,int y){ if(x<0||y<0||x>=w||y>=h) return 0; unsigned int v; memcpy(&v,buf+((size_t)y*stride_px+x)*4,4); return v; }
    void Write(int x,int y,unsigned int c){ if(x<0||y<0||x>=w||y>=h) return; memcpy(buf+((size_t)y*stride_px+x)*4,&c,4); }
    static float Edge(const ImVec2&a,const ImVec2&b,const ImVec2&p){ return (b.x-a.x)*(p.y-a.y)-(b.y-a.y)*(p.x-a.x); }

    void Blend(int x,int y,unsigned int src){
        int sa=(src>>24)&0xff; if(sa==0) return;
        if(sa>=255){ Write(x,y,src); return; }
        unsigned int dst=Read(x,y);
        int sr=src&0xff,sg=(src>>8)&0xff,sb=(src>>16)&0xff;
        int dr=dst&0xff,dg=(dst>>8)&0xff,db=(dst>>16)&0xff;
        Write(x,y,IM_COL32((sr*sa+dr*(255-sa))/255,(sg*sa+dg*(255-sa))/255,(sb*sa+db*(255-sa))/255,255));
    }
    static unsigned int MulC(unsigned int a,unsigned int b){
        int ar=a&0xff,ag=(a>>8)&0xff,ab=(a>>16)&0xff,aa=(a>>24)&0xff;
        int br=b&0xff,bg=(b>>8)&0xff,bb=(b>>16)&0xff,ba=(b>>24)&0xff;
        return IM_COL32(ar*br/255,ag*bg/255,ab*bb/255,aa*ba/255);
    }

    void Tri(const ImDrawVert* v0,const ImDrawVert* v1,const ImDrawVert* v2,
             const ImVec4& clip, RGBATex* tex){
        float minx=std::min({v0->pos.x,v1->pos.x,v2->pos.x}),maxx=std::max({v0->pos.x,v1->pos.x,v2->pos.x});
        float miny=std::min({v0->pos.y,v1->pos.y,v2->pos.y}),maxy=std::max({v0->pos.y,v1->pos.y,v2->pos.y});
        int x0=std::max(0,(int)floorf(minx)),x1=std::min(w-1,(int)ceilf(maxx));
        int y0=std::max(0,(int)floorf(miny)),y1=std::min(h-1,(int)ceilf(maxy));
        if(x0>x1||y0>y1) return;
        float A=Edge(v0->pos,v1->pos,v2->pos); if(fabsf(A)<1e-6f) return;
        bool textured = tex && tex->px && tex->w>0 && tex->h>0;
        for(int y=y0;y<=y1;++y) for(int x=x0;x<=x1;++x){
            if(x<clip.x||x>clip.z||y<clip.y||y>clip.w) continue;
            ImVec2 p((float)x+0.5f,(float)y+0.5f);
            float a=Edge(v1->pos,v2->pos,p),b=Edge(v2->pos,v0->pos,p),c=Edge(v0->pos,v1->pos,p);
            if(A>0){ if(a<0||b<0||c<0) continue; } else { if(a>0||b>0||c>0) continue; }
            a/=A;b/=A;c/=A;
            int cr=(int)((v0->col&0xff)*a+(v1->col&0xff)*b+(v2->col&0xff)*c);
            int cg=(int)(((v0->col>>8)&0xff)*a+((v1->col>>8)&0xff)*b+((v2->col>>8)&0xff)*c);
            int cb=(int)(((v0->col>>16)&0xff)*a+((v1->col>>16)&0xff)*b+((v2->col>>16)&0xff)*c);
            int ca=(int)(((v0->col>>24)&0xff)*a+((v1->col>>24)&0xff)*b+((v2->col>>24)&0xff)*c);
            cr=std::max(0,std::min(255,cr));cg=std::max(0,std::min(255,cg));
            cb=std::max(0,std::min(255,cb));ca=std::max(0,std::min(255,ca));
            unsigned int col=IM_COL32(cr,cg,cb,ca);
            if(textured){
                float u=v0->uv.x*a+v1->uv.x*b+v2->uv.x*c;
                float v=v0->uv.y*a+v1->uv.y*b+v2->uv.y*c;
                int tx=std::max(0,std::min(tex->w-1,(int)(u*tex->w)));
                int ty=std::max(0,std::min(tex->h-1,(int)(v*tex->h)));
                unsigned char* tp=tex->px+(ty*tex->w+tx)*4;
                col=MulC(col, IM_COL32(tp[0],tp[1],tp[2],tp[3]));
            }
            Blend(x,y,col);
        }
    }

    void Render(ImDrawData* dd){
        if(!dd||!buf) return;
        for(int n=0;n<dd->CmdListsCount;++n){
            const ImDrawList* cl=dd->CmdLists[n];
            const ImDrawVert* vtx=cl->VtxBuffer.Data; const ImDrawIdx* idx=cl->IdxBuffer.Data;
            for(int c=0;c<cl->CmdBuffer.Size;++c){
                const ImDrawCmd& cmd=cl->CmdBuffer[c];
                if(cmd.UserCallback){ cmd.UserCallback(cl,&cmd); continue; }
                RGBATex* tex=nullptr;
                if(cmd.TextureId==TEX_FONT) tex=&font;
                else if(cmd.TextureId==TEX_IMAGE){
                    if(use_remote.load() && remote.px && remote.w>0) tex=&remote;
                    else tex=&image;
                }
                ImVec4 clip=cmd.ClipRect;
                clip.x=std::max(0.0f,clip.x);clip.y=std::max(0.0f,clip.y);
                clip.z=std::min((float)w-1,clip.z);clip.w=std::min((float)h-1,clip.w);
                if(clip.x>clip.z||clip.y>clip.w) continue;
                // Respect per-command index offset. Without this, every command
                // restarts at idx[0], so text/image commands re-use the background
                // triangles -> Chinese becomes solid blocks and images never show.
                unsigned int ib = cmd.IdxOffset;      // first index of this command
                unsigned int vb = cmd.VtxOffset;      // vertex base for this command
                for(unsigned int i=ib;i<ib+cmd.ElemCount;i+=3)
                    Tri(&vtx[vb+idx[i]],&vtx[vb+idx[i+1]],&vtx[vb+idx[i+2]],clip,tex);
            }
        }
    }
};

#endif
