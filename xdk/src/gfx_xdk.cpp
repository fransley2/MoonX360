/*
 * Direct3D on the Xbox 360: one device with a physical-mode backbuffer,
 * shared by the logical 1280x720 UI (main
 * thread) and video presentation (render thread), a fullscreen-quad vertex
 * shader, and pixel shaders for RGB textures and YUV 4:2:0 planes.
 *
 * The device isn't thread-safe: each user takes it with gfx_begin(), which
 * also moves D3D's thread ownership to the caller.
 */
#include "xdk.h"
#include "crt_output_bridge.h"
#include "../../src/performance.h"
#include "../../src/timing.h"

#include <d3dx9shader.h>
#include <xgraphics.h>
#include <string.h>
#include <stdlib.h>

#include "../../src/ui/ui.h"
#include "../../src/ui/draw.h"
#include "../../src/ui/present_stats.h"
#include "../../src/config.h"
#include "../../src/ui/font.h"
#include "../../src/system_ui.h"
#include "../../src/display_policy.h"
#include "../../src/ui_layout_geometry.h"
#include "../../src/platform.h"
#include "../../src/input.h"
#include "../../src/overlay_hud.h"

static D3DDevice *dev;
static CRITICAL_SECTION dev_lock;
static volatile LONG system_ui_active;
/* Set when the Guide worker presented over the menu (its black clear). The
 * menu frame is gone from the screen even if no ui_present() ran meanwhile. */
static volatile LONG system_ui_overwrote;
static HANDLE system_listener;
/* XAM draws the Guide during Present, including when no video arrives or the
 * main thread is joining the transport. Never wait for Guide close in gfx_begin:
 * that stops the very Presents needed to draw/close it (SDK TCR 022). */
static void system_ui_present(bool idle_only)
{
    /* The notification reader must remain able to observe Guide close even if
     * a renderer is inside D3D. It never waits for another device owner. */
    if(!TryEnterCriticalSection(&dev_lock))return;
    if(gfx_system_ui_active() && (!idle_only || !video_xdk_is_streaming())) {
        dev->AcquireThreadOwnership();
        dev->Clear(0,NULL,D3DCLEAR_TARGET,0xff000000,1.0f,0);
        dev->Present(NULL,NULL,NULL,NULL);
        dev->ReleaseThreadOwnership();
        InterlockedExchange(&system_ui_overwrote,1);
    }
    LeaveCriticalSection(&dev_lock);
}
void gfx_present_system_ui(void) {system_ui_present(false);}
static DWORD WINAPI system_ui_main(LPVOID)
{
    struct system_ui_state state={0};
    for(;;) {
        WaitForSingleObject(system_listener,state.active?16:32);
        DWORD id;ULONG_PTR value;
        while(XNotifyGetNext(system_listener,0,&id,&value))if(id==XN_SYS_UI && system_ui_change(&state,value!=0)) {
            InterlockedExchange(&system_ui_active,state.active?1:0);
            crt_bridge_on_system_ui(state.active);
            plat_log(state.active?"[SYSUI] opened; Guide presentation active\n":"[SYSUI] closed; video presentation resumed\n");
        }
        if(state.active)system_ui_present(true); /* stream renderer owns Guide Presents while running */
    }
}
bool gfx_system_ui_active(void) {return InterlockedCompareExchange(&system_ui_active,0,0)!=0;}
void gfx_system_ui_init(void)
{
    system_listener=XNotifyCreateListener(XNOTIFY_SYSTEM);
    if(!system_listener || system_listener==INVALID_HANDLE_VALUE){plat_log("[SYSUI] listener unavailable\n");return;}
    /* D3D/XAM run on this stack when presenting an idle menu's Guide. XDK
     * stacks cannot grow; overflow freezes the title (SDK CreateThread). */
    HANDLE worker=CreateThread(NULL,512*1024,system_ui_main,NULL,0,NULL);
    if(worker)CloseHandle(worker); /* process-lifetime listener, never a session-owned handle */
    else {CloseHandle(system_listener);system_listener=NULL;plat_log("[SYSUI] worker unavailable\n");}
}
static D3DVertexDeclaration *decl;
static D3DVertexShader *vs;
static D3DPixelShader *ps[10];
static int ui_safe_area;
static int backbuffer_width=1280, backbuffer_height=720;
static int saved_ui_bb_width=1280, saved_ui_bb_height=720;
static bool crt_240p_bb_active=false;
static int layout_width=1280;
static int ui_layout_choice;
static volatile LONG stream_layout_width;
static int layout_height=720;
static int display_width=1280, display_height=720;
static float display_refresh;
static bool display_is_interlaced,display_mode_known,display_is_widescreen=true;
static int active_display_mode=0;
static LARGE_INTEGER gfx_frequency;

struct vertex {
    float x, y;     /* clip space */
    float u, v;
};

static const char vs_src[] =
    "struct V { float4 pos : POSITION; float2 uv : TEXCOORD0; };\n"
    "V main(V v) { return v; }\n";

static const char ps_rgb_src[] =
    "sampler rgb : register(s0);\n"
    "float4 main(float2 uv : TEXCOORD0) : COLOR { return float4(tex2D(rgb, uv).rgb, 1); }\n";

/* HUDs need texture alpha. Keep opaque RGB/video sampling unchanged. */
static const char ps_rgba_src[] =
    "sampler rgba : register(s0);\n"
    "float4 main(float2 uv : TEXCOORD0) : COLOR { return tex2D(rgba, uv); }\n";

/* Limited range: c0 contains the session matrix coefficients selected with
 * the SAME colorspace as the host request. Set once before presentation. */
static const char ps_yuv_src[] =
    "sampler ty : register(s0);\n"
    "sampler tu : register(s1);\n"
    "sampler tv : register(s2);\n"
    "float4 chroma : register(c0);\n"
    "float4 main(float2 uv : TEXCOORD0) : COLOR {\n"
    "    float y = 1.164383 * (tex2D(ty, uv).r - 0.062745);\n"
    "    float u = tex2D(tu, uv).r - 0.501961;\n"
    "    float v = tex2D(tv, uv).r - 0.501961;\n"
    "    return float4(y + chroma.x * v, y + chroma.y * u + chroma.z * v, y + chroma.w * u, 1);\n"
    "}\n";

/* Single pass: 5 luma + U/V, local contrast protects large edges.
 * The small luma residual is capped; chroma remains untouched. */
static const char ps_yuv_quality_src[] =
    "sampler ty : register(s0);\n"
    "sampler tu : register(s1);\n"
    "sampler tv : register(s2);\n"
    "float4 chroma : register(c0);\n"
    "float4 texel : register(c1);\n"
    "float4 main(float2 uv : TEXCOORD0) : COLOR {\n"
    " float c=tex2D(ty,uv).r;\n"
    " float4 n=float4(tex2D(ty,uv-float2(texel.x,0)).r,tex2D(ty,uv+float2(texel.x,0)).r,\n"
    "                 tex2D(ty,uv-float2(0,texel.y)).r,tex2D(ty,uv+float2(0,texel.y)).r);\n"
    " float4 diff=n-c;\n"
    " float4 weight=saturate(1-abs(diff)*(255.0/12.0));\n"
    " float smooth=c+0.20*dot(diff,weight)*0.25;\n"
    " float edge=max(max(abs(diff.x),abs(diff.y)),max(abs(diff.z),abs(diff.w)));\n"
    " float detail=c-dot(n,float4(0.25,0.25,0.25,0.25));\n"
    " float sharpen=clamp(detail,-2.0/255.0,2.0/255.0)*0.20*saturate(edge*(255.0/6.0))*saturate(1-edge*(255.0/32.0));\n"
    " float y=1.164383*(saturate(smooth+sharpen)-0.062745);\n"
    " float u=tex2D(tu,uv).r-0.501961;float v=tex2D(tv,uv).r-0.501961;\n"
    " return float4(y+chroma.x*v,y+chroma.y*u+chroma.z*v,y+chroma.w*u,1);\n"
    "}\n";

/* Spatial only: no history, no reference-picture writes, no extra pass.
 * Asymmetric vertical edges reduce the filter strength to protect text boundaries. */
static const char ps_yuv_crt_src[] =
    "sampler ty:register(s0); sampler tu:register(s1); sampler tv:register(s2);\n"
    "float4 chroma:register(c0); float4 texel:register(c1);\n"
    "float4 main(float2 uv:TEXCOORD0):COLOR {\n"
    " float c=tex2D(ty,uv).r;\n"
    " float a=tex2D(ty,uv-float2(0,texel.y)).r;\n"
    " float b=tex2D(ty,uv+float2(0,texel.y)).r;\n"
    " float strength=saturate(1-abs(a-b)*4);\n"
    " float y=1.164383*(c+0.125*(a+b-2*c)*strength-0.062745);\n"
    " float u=tex2D(tu,uv).r-0.501961;float v=tex2D(tv,uv).r-0.501961;\n"
    " return float4(y+chroma.x*v,y+chroma.y*u+chroma.z*v,y+chroma.w*u,1);\n"
    "}\n";

/* Presentation-only temporal transition: two distinct raw YUV inputs, no feedback. */
static const char ps_yuv_smooth_src[] =
    "sampler ty:register(s0); sampler tu:register(s1); sampler tv:register(s2);\n"
    "sampler hy:register(s3); sampler hu:register(s4); sampler hv:register(s5);\n"
    "float4 chroma:register(c0); float4 texel:register(c1); float4 transition:register(c2);\n"
    "float4 main(float2 uv:TEXCOORD0):COLOR {\n"
    " float3 c=float3(tex2D(ty,uv).r,tex2D(tu,uv).r,tex2D(tv,uv).r);\n"
    " float3 p=float3(tex2D(hy,uv).r,tex2D(hu,uv).r,tex2D(hv,uv).r);\n"
    " float3 diff=abs(c-p);\n"
    " float gate=saturate((transition.y-diff.x)*transition.z)*saturate(1-max(diff.y,diff.z)*transition.w);\n"
    " float alpha=transition.x*gate;\n"
    " float3 mixed=c+alpha*(p-c);\n"
    " float y=1.164383*(mixed.x-0.062745);\n"
    " float u=mixed.y-0.501961;float v=mixed.z-0.501961;\n"
    " return float4(y+chroma.x*v,y+chroma.y*u+chroma.z*v,y+chroma.w*u,1);\n"
    "}\n";

static const char ps_yuv_smooth_crt_src[] =
    "sampler ty:register(s0); sampler tu:register(s1); sampler tv:register(s2);\n"
    "sampler hy:register(s3); sampler hu:register(s4); sampler hv:register(s5);\n"
    "float4 chroma:register(c0); float4 texel:register(c1); float4 transition:register(c2);\n"
    "float4 main(float2 uv:TEXCOORD0):COLOR {\n"
    " float3 c=float3(tex2D(ty,uv).r,tex2D(tu,uv).r,tex2D(tv,uv).r);\n"
    " float3 p=float3(tex2D(hy,uv).r,tex2D(hu,uv).r,tex2D(hv,uv).r);\n"
    " float3 diff=abs(c-p);\n"
    " float gate=saturate((transition.y-diff.x)*transition.z)*saturate(1-max(diff.y,diff.z)*transition.w);\n"
    " float alpha=transition.x*gate;\n"
    " float3 mixed=c+alpha*(p-c);\n"
    " float a=tex2D(ty,uv-float2(0,texel.y)).r;\n"
    " float b=tex2D(ty,uv+float2(0,texel.y)).r;\n"
    " mixed.x+=0.125*(a+b-2*c.x)*saturate(1-abs(a-b)*4);\n"
    " float y=1.164383*(mixed.x-0.062745);\n"
    " float u=mixed.y-0.501961;float v=mixed.z-0.501961;\n"
    " return float4(y+chroma.x*v,y+chroma.y*u+chroma.z*v,y+chroma.w*u,1);\n"
    "}\n";

/* r49 B2: Catmull-Rom bicubic luma (5 bilinear taps) + optional clamped mild sharpening (c2.x). */
static const char ps_yuv_bicubic_src[] =
    "sampler ty : register(s0);\n"
    "sampler tu : register(s1);\n"
    "sampler tv : register(s2);\n"
    "float4 chroma : register(c0);\n"
    "float4 texel : register(c1);\n"
    "float4 params : register(c2);\n"
    "float4 main(float2 uv : TEXCOORD0) : COLOR {\n"
    " float2 samplePos = uv * texel.zw;\n"
    " float2 texPos1 = floor(samplePos - 0.5) + 0.5;\n"
    " float2 f = samplePos - texPos1;\n"
    " float2 f2 = f * f;\n"
    " float2 f3 = f2 * f;\n"
    " float2 w0 = f * (-0.5) + f2 - 0.5 * f3;\n"
    " float2 w1 = 1.0 - 2.5 * f2 + 1.5 * f3;\n"
    " float2 w2 = 0.5 * f + 2.0 * f2 - 1.5 * f3;\n"
    " float2 w3 = -0.5 * f2 + 0.5 * f3;\n"
    " float2 w12 = w1 + w2;\n"
    " float2 tc0 = (texPos1 - 1.0) * texel.xy;\n"
    " float2 tc3 = (texPos1 + 2.0) * texel.xy;\n"
    " float2 tc12 = (texPos1 + w2 / w12) * texel.xy;\n"
    " float sC = tex2D(ty, tc12).r;\n"
    " float sT = tex2D(ty, float2(tc12.x, tc0.y)).r;\n"
    " float sB = tex2D(ty, float2(tc12.x, tc3.y)).r;\n"
    " float sL = tex2D(ty, float2(tc0.x, tc12.y)).r;\n"
    " float sR = tex2D(ty, float2(tc3.x, tc12.y)).r;\n"
    " float wC = w12.x * w12.y;\n"
    " float wT = w12.x * w0.y;\n"
    " float wB = w12.x * w3.y;\n"
    " float wL = w0.x * w12.y;\n"
    " float wR = w3.x * w12.y;\n"
    " float yBic = (sC * wC + sT * wT + sB * wB + sL * wL + sR * wR) / (wC + wT + wB + wL + wR);\n"
    " float detail = yBic - 0.25 * (sT + sB + sL + sR);\n"
    " float yRaw = saturate(yBic + params.x * clamp(detail, -0.06, 0.06));\n"
    " float y = 1.164383 * (yRaw - 0.062745);\n"
    " float u = tex2D(tu, uv).r - 0.501961;\n"
    " float v = tex2D(tv, uv).r - 0.501961;\n"
    " return float4(y + chroma.x * v, y + chroma.y * u + chroma.z * v, y + chroma.w * u, 1);\n"
    "}\n";

/* r50 P1: Presentation-only adaptive luma deblocking on 4x4 and 8x8 block boundaries.
 * Never touches decoder reference pictures. Smooths p0/q0 only when |p0-q0|<alpha and
 * |p1-p0|<beta and |q1-q0|<beta (c2 = alpha, beta, str8, str4; max 2 samples per side). */
static const char ps_yuv_post_deblock_src[] =
    "sampler ty : register(s0);\n"
    "sampler tu : register(s1);\n"
    "sampler tv : register(s2);\n"
    "float4 chroma : register(c0);\n"
    "float4 texel : register(c1);\n"
    "float4 params : register(c2);\n"
    "float4 main(float2 uv : TEXCOORD0) : COLOR {\n"
    " float2 pix = floor(uv * texel.zw);\n"
    " float2 ctr = (pix + 0.5) * texel.xy;\n"
    " float c = tex2D(ty, ctr).r;\n"
    " float mx4 = pix.x - 4.0 * floor(pix.x * 0.25);\n"
    " float mx8 = pix.x - 8.0 * floor(pix.x * 0.125);\n"
    " float sx = (mx4 < 0.5) ? -1.0 : 1.0;\n"
    " float isE4x = (mx4 < 0.5 || mx4 > 2.5) ? 1.0 : 0.0;\n"
    " float isE8x = (mx8 < 0.5 || mx8 > 6.5) ? 1.0 : 0.0;\n"
    " float q0x = tex2D(ty, ctr + float2(sx * texel.x, 0.0)).r;\n"
    " float p1x = tex2D(ty, ctr + float2(-sx * texel.x, 0.0)).r;\n"
    " float q1x = tex2D(ty, ctr + float2(2.0 * sx * texel.x, 0.0)).r;\n"
    " float gx = step(abs(q0x - c), params.x) * step(abs(p1x - c), params.y) * step(abs(q1x - q0x), params.y);\n"
    " float wx = isE8x * params.z + (isE4x - isE8x) * params.w;\n"
    " float dx = (q0x - c) * (wx * gx);\n"
    " float my4 = pix.y - 4.0 * floor(pix.y * 0.25);\n"
    " float my8 = pix.y - 8.0 * floor(pix.y * 0.125);\n"
    " float sy = (my4 < 0.5) ? -1.0 : 1.0;\n"
    " float isE4y = (my4 < 0.5 || my4 > 2.5) ? 1.0 : 0.0;\n"
    " float isE8y = (my8 < 0.5 || my8 > 6.5) ? 1.0 : 0.0;\n"
    " float q0y = tex2D(ty, ctr + float2(0.0, sy * texel.y)).r;\n"
    " float p1y = tex2D(ty, ctr + float2(0.0, -sy * texel.y)).r;\n"
    " float q1y = tex2D(ty, ctr + float2(0.0, 2.0 * sy * texel.y)).r;\n"
    " float gy = step(abs(q0y - c), params.x) * step(abs(p1y - c), params.y) * step(abs(q1y - q0y), params.y);\n"
    " float wy = isE8y * params.z + (isE4y - isE8y) * params.w;\n"
    " float dy = (q0y - c) * (wy * gy);\n"
    " float yRaw = saturate(c + dx + dy);\n"
    " float y = 1.164383 * (yRaw - 0.062745);\n"
    " float u = tex2D(tu, uv).r - 0.501961;\n"
    " float v = tex2D(tv, uv).r - 0.501961;\n"
    " return float4(y + chroma.x * v, y + chroma.y * u + chroma.z * v, y + chroma.w * u, 1);\n"
    "}\n";

/* Clean-room single-pass YUV Sharp-Bilinear pixel shader (c2 = scale_x, scale_y, point_y_240p, 0).
 * Preserves sharp texel interiors while keeping bilinear anti-aliased subpixel transitions.
 * point_y_240p is enabled strictly when active 240p backbuffer presents 240p-class streams. */
static const char ps_yuv_sharp_bilinear_src[] =
    "sampler ty : register(s0);\n"
    "sampler tu : register(s1);\n"
    "sampler tv : register(s2);\n"
    "float4 chroma : register(c0);\n"
    "float4 texel : register(c1);\n"
    "float4 params : register(c2);\n"
    "float4 main(float2 uv : TEXCOORD0) : COLOR {\n"
    " float2 scale = max(params.xy, float2(1.0, 1.0));\n"
    " float2 tpos = uv * texel.zw - 0.5;\n"
    " float2 base = floor(tpos);\n"
    " float2 f = tpos - base;\n"
    " float2 fSharp = saturate((f - 0.5) * scale + 0.5);\n"
    " float fPointY = step(0.5, f.y);\n"
    " float2 fOut = float2(fSharp.x, lerp(fSharp.y, fPointY, params.z));\n"
    " float2 uvY = (base + 0.5 + fOut) * texel.xy;\n"
    " float y = 1.164383 * (tex2D(ty, uvY).r - 0.062745);\n"
    " float u = tex2D(tu, uv).r - 0.501961;\n"
    " float v = tex2D(tv, uv).r - 0.501961;\n"
    " return float4(y + chroma.x * v, y + chroma.y * u + chroma.z * v, y + chroma.w * u, 1);\n"
    "}\n";

bool gfx_bicubic_available(void) { return ps[GFX_SHADER_YUV_BICUBIC] != NULL; }
bool gfx_post_deblock_available(void) { return ps[GFX_SHADER_YUV_POST_DEBLOCK] != NULL; }
bool gfx_sharp_bilinear_available(void) { return ps[GFX_SHADER_YUV_SHARP_BILINEAR] != NULL; }
bool gfx_crt_240p_backbuffer_active(void) { return crt_240p_bb_active; }

bool gfx_smoothing_available(bool crt)
{
    return ps[crt?GFX_SHADER_YUV_SMOOTH_CRT:GFX_SHADER_YUV_SMOOTH]!=NULL;
}
uint64_t gfx_texture_allocation_bytes(D3DTexture *texture)
{
    UINT base=0,mip=0;
    XGGetTextureLayout((D3DBaseTexture*)texture,NULL,&base,NULL,NULL,1,NULL,&mip,NULL,NULL,1);
    return (uint64_t)base+mip; // SDK allocation layout sizes, not logical row footprint
}

bool gfx_crt_clarity_available(void)
{
    return !crt_240p_bb_active && ps[GFX_SHADER_CRT_CLARITY] && display_mode_known && display_height==480 && display_is_interlaced &&
        display_refresh>=59 && display_refresh<=61;
}
bool gfx_crt_shader_compiled(void){return ps[GFX_SHADER_CRT_CLARITY]!=NULL;}
void gfx_ui_viewport(int cw,int ch,int ow,int oh,int *l,int *t,int *r,int *b)
{
    ui_layout_safe_viewport(cw,ch,ow,oh,ui_safe_area,l,t,r,b);
}
uint64_t gfx_now_us(void)
{
    LARGE_INTEGER t;QueryPerformanceCounter(&t);
    return moonx_ticks_to_us((uint64_t)t.QuadPart,(uint64_t)gfx_frequency.QuadPart);
}
void gfx_backbuffer_size(int *w,int *h) { *w=backbuffer_width;*h=backbuffer_height; }
void gfx_display_size(int *w,int *h) { *w=display_width;*h=display_height; }
float gfx_display_hz(void) {return display_refresh;}
bool gfx_display_interlaced(void) {return display_is_interlaced;}
bool gfx_display_known(void){return display_mode_known;}
bool gfx_display_widescreen(void){return display_is_widescreen;}
int gfx_resolved_ui_layout(int layout)
{
    return ui_layout_resolve_display(layout, active_display_mode, display_width, display_height,
                                     display_is_widescreen, backbuffer_width, backbuffer_height);
}
bool gfx_quality_available(void) { return ps[GFX_SHADER_YUV_QUALITY]!=NULL; }
bool gfx_fence_pending(DWORD fence) { return fence && D3DDevice_IsFencePending(fence)!=FALSE; }

static ID3DXBuffer *compile(const char *src, const char *profile)
{
    ID3DXBuffer *code = NULL, *errors = NULL;
    HRESULT hr = D3DXCompileShader(src, (UINT)strlen(src), NULL, NULL, "main", profile, 0, &code, &errors, NULL);

    if (errors) {
        OutputDebugStringA((const char *)errors->GetBufferPointer());
        errors->Release();
    }
    return SUCCEEDED(hr) ? code : NULL;
}

bool gfx_init(void)
{
    static const D3DVERTEXELEMENT9 elements[] = {
        { 0, 0, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
        { 0, 8, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
        D3DDECL_END()
    };
    const char *ps_src[10] = { ps_rgb_src, ps_yuv_src, ps_yuv_quality_src, ps_rgba_src, ps_yuv_crt_src, ps_yuv_smooth_src, ps_yuv_smooth_crt_src, ps_yuv_bicubic_src, ps_yuv_post_deblock_src, ps_yuv_sharp_bilinear_src };
    Direct3D *d3d = Direct3DCreate9(D3D_SDK_VERSION);
    D3DPRESENT_PARAMETERS pp;
    XVIDEO_MODE mode;
    ID3DXBuffer *code;
    int i;

    if (d3d == NULL)
        return false;
    QueryPerformanceFrequency(&gfx_frequency);
    ZeroMemory(&mode,sizeof(mode));XGetVideoMode(&mode);
    display_is_widescreen = true;
    if (mode.dwDisplayWidth && mode.dwDisplayHeight) {
        display_width=(int)mode.dwDisplayWidth;display_height=(int)mode.dwDisplayHeight;
        display_refresh=mode.RefreshRate;display_is_interlaced=mode.fIsInterlaced!=FALSE;display_mode_known=mode.RefreshRate>=20;
        display_is_widescreen=mode.fIsWideScreen!=FALSE;
    } else if (mode.dwDisplayWidth==0 && mode.dwDisplayHeight==0) {
        display_is_widescreen=mode.fIsWideScreen!=FALSE;
    }
    struct config initial;config_load(&initial);
    ui_safe_area=initial.ui_safe_area;
    ui_layout_choice=initial.ui_layout;
    active_display_mode=initial.display_mode;
    int render_mode=initial.display_mode;
    if(render_mode==0 && display_output_is_4_3((int)mode.dwDisplayWidth,(int)mode.dwDisplayHeight,
                                              mode.fIsWideScreen!=FALSE))render_mode=4;
    display_render_size(render_mode,display_width,display_height,&backbuffer_width,&backbuffer_height);
    ui_layout_canvas_size(ui_layout_resolve_display(ui_layout_choice,active_display_mode,display_width,display_height,
                                                    display_is_widescreen,backbuffer_width,backbuffer_height),
                          &layout_width,&layout_height);
    ZeroMemory(&pp, sizeof(pp));
    pp.BackBufferWidth = backbuffer_width;
    pp.BackBufferHeight = backbuffer_height;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferCount = 1;
    pp.MultiSampleType = D3DMULTISAMPLE_NONE;
    pp.EnableAutoDepthStencil = FALSE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    if (FAILED(d3d->CreateDevice(0, D3DDEVTYPE_HAL, NULL, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &dev))) {
        if (dev) { dev->Release();dev=NULL; }
        backbuffer_width=UI_LOGICAL_WIDTH;backbuffer_height=UI_LOGICAL_HEIGHT;
        pp.BackBufferWidth=backbuffer_width;pp.BackBufferHeight=backbuffer_height;
        if (FAILED(d3d->CreateDevice(0,D3DDEVTYPE_HAL,NULL,D3DCREATE_HARDWARE_VERTEXPROCESSING,&pp,&dev))) {
            d3d->Release();return false;
        }
    }
    d3d->Release();

    if (FAILED(dev->CreateVertexDeclaration(elements, &decl)))
        return false;
    code = compile(vs_src, "vs_3_0");
    if (code == NULL || FAILED(dev->CreateVertexShader((const DWORD *)code->GetBufferPointer(), &vs)))
        return false;
    code->Release();
    for (i = 0; i < 10; i++) {
        code = compile(ps_src[i], "ps_3_0");
        if (code == NULL || FAILED(dev->CreatePixelShader((const DWORD *)code->GetBufferPointer(), &ps[i]))) {
            if (code) code->Release();
            ps[i]=NULL;
            if (i==GFX_SHADER_YUV_QUALITY || i==GFX_SHADER_CRT_CLARITY || i==GFX_SHADER_YUV_SMOOTH || i==GFX_SHADER_YUV_SMOOTH_CRT || i==GFX_SHADER_YUV_BICUBIC || i==GFX_SHADER_YUV_POST_DEBLOCK || i==GFX_SHADER_YUV_SHARP_BILINEAR) continue;
            return false;
        }
        code->Release();
    }
    saved_ui_bb_width = backbuffer_width;
    saved_ui_bb_height = backbuffer_height;
    crt_240p_bb_active = false;
    for (i = 0; i < 6; i++) {
        dev->SetSamplerState(i, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(i, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(i, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        dev->SetSamplerState(i, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(i, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    }
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
    dev->SetRenderState(D3DRS_HALFPIXELOFFSET, TRUE); /* SDK: DX10-style texel centers */
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);

    InitializeCriticalSection(&dev_lock);
    dev->ReleaseThreadOwnership();   /* gfx_begin() takes it per use */
    return true;
}

static void apply_default_device_states(D3DDevice *d)
{
    int i;
    for (i = 0; i < 6; i++) {
        d->SetSamplerState(i, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        d->SetSamplerState(i, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        d->SetSamplerState(i, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        d->SetSamplerState(i, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        d->SetSamplerState(i, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    }
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    d->SetRenderState(D3DRS_HALFPIXELOFFSET, TRUE);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
}

static void gfx_mouse_clear(void);

bool gfx_set_crt_240p_backbuffer(bool enable)
{
    D3DPRESENT_PARAMETERS pp;
    HRESULT hr;
    int target_w = enable ? 640 : (saved_ui_bb_width > 0 ? saved_ui_bb_width : 640);
    int target_h = enable ? 240 : (saved_ui_bb_height > 0 ? saved_ui_bb_height : 480);

    if (!dev) return false;
    if (crt_240p_bb_active == enable && backbuffer_width == target_w && backbuffer_height == target_h)
        return true;

    EnterCriticalSection(&dev_lock);
    dev->AcquireThreadOwnership();
    dev->BlockUntilIdle();
    for (int i = 0; i < 6; i++) dev->SetTexture(i, NULL);
    dev->SetVertexShader(NULL);
    dev->SetPixelShader(NULL);
    gfx_overlay_clear(dev);
    gfx_stream_menu_reset(dev);
    gfx_mouse_clear();

    ZeroMemory(&pp, sizeof(pp));
    pp.BackBufferWidth = (UINT)target_w;
    pp.BackBufferHeight = (UINT)target_h;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferCount = 1;
    pp.MultiSampleType = D3DMULTISAMPLE_NONE;
    pp.EnableAutoDepthStencil = FALSE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;

    if (enable) {
        pp.Flags = D3DPRESENTFLAG_NO_LETTERBOX;
        pp.VideoScalerParameters.ScalerSourceRect.x1 = 0;
        pp.VideoScalerParameters.ScalerSourceRect.y1 = 0;
        pp.VideoScalerParameters.ScalerSourceRect.x2 = 640;
        pp.VideoScalerParameters.ScalerSourceRect.y2 = 240;
        pp.VideoScalerParameters.ScaledOutputWidth = (DWORD)(display_width > 0 ? display_width : 640);
        pp.VideoScalerParameters.ScaledOutputHeight = (DWORD)(display_height > 0 ? display_height : 480);
        pp.VideoScalerParameters.FilterProfile = 0;
    }

    hr = dev->Reset(&pp);
    if (FAILED(hr) && enable) {
        ZeroMemory(&pp.VideoScalerParameters, sizeof(pp.VideoScalerParameters));
        pp.Flags = D3DPRESENTFLAG_NO_LETTERBOX;
        hr = dev->Reset(&pp);
    }

    if (SUCCEEDED(hr)) {
        backbuffer_width = target_w;
        backbuffer_height = target_h;
        crt_240p_bb_active = enable;
        apply_default_device_states(dev);
        dev->Clear(0, NULL, D3DCLEAR_TARGET, 0xff000000, 1.0f, 0);
        dev->BlockUntilIdle();
    } else {
        char logbuf[96];
        apply_default_device_states(dev);
        snprintf(logbuf, sizeof(logbuf), "[GFX] dev->Reset(%dx%d, enable=%d) failed: 0x%08lX\n",
                 target_w, target_h, enable ? 1 : 0, (unsigned long)hr);
        plat_log(logbuf);
    }

    dev->ReleaseThreadOwnership();
    LeaveCriticalSection(&dev_lock);
    return SUCCEEDED(hr);
}

D3DDevice *gfx_begin(void)
{
    EnterCriticalSection(&dev_lock);
    dev->AcquireThreadOwnership();return dev;
}

void gfx_end(void)
{
    dev->ReleaseThreadOwnership();
    LeaveCriticalSection(&dev_lock);
}

void gfx_quiesce_for_launch(void)
{
    if (!dev) return;
    D3DDevice *d = gfx_begin();   /* intentionally never released */
    d->BlockUntilIdle();
}
void gfx_wait_fence(D3DDevice *d,DWORD fence)
{
    (void)d;
    while(gfx_fence_pending(fence)) {
        gfx_end();Sleep(1);gfx_begin(); /* let the Guide presenter run during cleanup */
    }
}

void gfx_draw_rect_uv(D3DDevice *d, int shader, float x0, float y0, float x1, float y1,
                      float u0, float v0, float u1, float v1)
{
    struct vertex q[4];
    float l = x0 / GFX_WIDTH * 2 - 1, r = x1 / GFX_WIDTH * 2 - 1;
    float t = 1 - y0 / GFX_HEIGHT * 2, b = 1 - y1 / GFX_HEIGHT * 2;

    q[0].x = l; q[0].y = t; q[0].u = u0; q[0].v = v0;
    q[1].x = r; q[1].y = t; q[1].u = u1; q[1].v = v0;
    q[2].x = l; q[2].y = b; q[2].u = u0; q[2].v = v1;
    q[3].x = r; q[3].y = b; q[3].u = u1; q[3].v = v1;
    d->SetVertexDeclaration(decl);
    d->SetVertexShader(vs);
    {
        D3DPixelShader *selected=(shader>=0 && shader<10)?ps[shader]:NULL;
        if(!selected)selected=(shader==GFX_SHADER_RGB || shader==GFX_SHADER_RGBA)?ps[GFX_SHADER_RGB]:ps[GFX_SHADER_YUV_FAST];
        d->SetPixelShader(selected);
    }
    d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(q[0]));
}

void gfx_draw_rect(D3DDevice *d, int shader, float x0, float y0, float x1, float y1)
{
    gfx_draw_rect_uv(d, shader, x0, y0, x1, y1, 0.0f, 0.0f, 1.0f, 1.0f);
}
void ui_configure_layout(int layout,int source_w,int source_h)
{
    int width,height;
    (void)source_w;(void)source_h;
    int resolved=ui_layout_resolve_display(layout,active_display_mode,display_width,display_height,
                                           display_is_widescreen,backbuffer_width,backbuffer_height);
    ui_layout_canvas_size(resolved,&width,&height);
    if(width!=layout_width || height!=layout_height) {
        if(!ui_init_layout(width,height,resolved)) {
            plat_log("[UI] Canvas resize failed; keeping the previous layout\n");
            return;
        }
        layout_width=width;
        layout_height=height;
    }
    ui_layout_choice=layout;
}

void gfx_set_stream_layout(int width,int height)
{
    /* Stream resolution changes must never override the active display/manual UI layout. */
    (void)width;(void)height;
    InterlockedExchange(&stream_layout_width,0);
}

int gfx_layout_width(void)
{
    int stream_width=stream_layout_width;
    return stream_width?stream_width:layout_width;
}
void gfx_draw_layout_rect(D3DDevice *d,int shader,float x0,float y0,float x1,float y1)
{
    int left,top,right,bottom;
    int width=gfx_layout_width();
    gfx_ui_viewport(width,layout_height,backbuffer_width,backbuffer_height,
                       &left,&top,&right,&bottom);
    float sx=(right-left)/(float)width,sy=(bottom-top)/(float)layout_height;
    gfx_draw_rect(d,shader,
                  (left+x0*sx)*GFX_WIDTH/backbuffer_width,
                  (top+y0*sy)*GFX_HEIGHT/backbuffer_height,
                  (left+x1*sx)*GFX_WIDTH/backbuffer_width,
                  (top+y1*sy)*GFX_HEIGHT/backbuffer_height);
}

bool gfx_upload(D3DTexture *tex, const void *src, int src_pitch, int row_bytes, int rows)
{
    D3DLOCKED_RECT lr;
    const BYTE *s = (const BYTE *)src;
    BYTE *d;
    int y;

    if (tex == NULL || src == NULL || row_bytes <= 0 || rows <= 0 || src_pitch < row_bytes)
        return false;
    if (FAILED(tex->LockRect(0, &lr, NULL, 0)))
        return false;
    if (lr.pBits == NULL || lr.Pitch < row_bytes) {
        tex->UnlockRect(0);
        return false;
    }
    d = (BYTE *)lr.pBits;
    /* Usage=0 textures use write-combined GPU memory. XMemCpy requires
     * cached memory even when both pointers are 128-byte aligned. Keep the
     * OLD memcpy path here; staging planes in cached RAM may use XMemCpy. */
    if (lr.Pitch == src_pitch && src_pitch == row_bytes) {
        memcpy(d, s, (size_t)row_bytes * rows);
    } else {
        for (y = 0; y < rows; y++)
            memcpy(d + (size_t)y * lr.Pitch, s + (size_t)y * src_pitch, row_bytes);
    }
    tex->UnlockRect(0);
    return true;
}

bool gfx_upload_timed(D3DTexture *tex,const void *src,int src_pitch,int row_bytes,int rows,struct gfx_copy_cost *cost)
{
    if (!cost) return gfx_upload(tex,src,src_pitch,row_bytes,rows);
    D3DLOCKED_RECT lr;int y;
    if (!tex || !src || row_bytes<=0 || rows<=0 || src_pitch<row_bytes) return false;
    uint64_t t=gfx_now_us();ZeroMemory(&lr,sizeof(lr));
    if (FAILED(tex->LockRect(0,&lr,NULL,0))) return false;
    if (!lr.pBits || lr.Pitch<row_bytes) { tex->UnlockRect(0);return false; }
    uint64_t done=gfx_now_us();cost->lock_us+=(DWORD)(done-t);t=done;
    /* LEGACY write-combined destination: memcpy ONLY, never XMemCpy. */
    if (lr.Pitch==src_pitch && src_pitch==row_bytes) memcpy(lr.pBits,src,(size_t)row_bytes*rows);
    else for (y=0;y<rows;y++) memcpy((BYTE*)lr.pBits+(size_t)y*lr.Pitch,(const BYTE*)src+(size_t)y*src_pitch,row_bytes);
    done=gfx_now_us();cost->copy_us+=(DWORD)(done-t);t=done;
    bool ok=SUCCEEDED(tex->UnlockRect(0));cost->lock_us+=(DWORD)(gfx_now_us()-t);return ok;
}

/* XDK 21256.3 D3DLOCK documentation: keep CPU flush AND GPU invalidation
 * on UnlockRect. NOOVERWRITE avoids resource waits only because our slot
 * owner proves its previous unbound + InsertFence has completed. */
static bool gfx_cached_upload_impl(D3DTexture *texture,const BYTE *src,int src_pitch,
                                   int width,int height,struct gfx_copy_cost *cost,bool prevalidated)
{
    D3DLOCKED_RECT lr;
    uint64_t t=cost?gfx_now_us():0, copied;
    int y;
    if (!texture || !src || width<=0 || height<=0 || src_pitch<width ||
        !(texture->Common & D3DCOMMON_CPU_CACHED_MEMORY)) return false;
    if (!prevalidated) {
        D3DSURFACE_DESC desc;
        texture->GetLevelDesc(0,&desc);
        if (desc.Format!=D3DFMT_LIN_L8 || desc.Width!=(UINT)width || desc.Height!=(UINT)height) return false;
    }
    ZeroMemory(&lr,sizeof(lr));
    if (FAILED(texture->LockRect(0,&lr,NULL,D3DLOCK_NOOVERWRITE))) return false;
    if (!lr.pBits || lr.Pitch<width ||
        (uint64_t)(unsigned)lr.Pitch*height>0x7fffffffU ||
        (uint64_t)(unsigned)src_pitch*height>0x7fffffffU) {
        texture->UnlockRect(0);return false;
    }
    if (cost) { copied=gfx_now_us();cost->lock_us+=(DWORD)(copied-t);t=copied; }
    /* Checked cached destination ONLY. AVFrame is av_malloc cached RAM.
     * XMemCpy has no alignment restrictions (local xbox.h / XMemCpy.htm).
     * Never route Usage=0 write-combined video/UI textures into this helper. */
#if defined(_XBOX) && defined(XDK_YUV_STREAMING_COPY) && XDK_YUV_STREAMING_COPY
    if (lr.Pitch==width && src_pitch==width) XMemCpyStreaming_Cached(lr.pBits,src,(size_t)width*height);
    else for (y=0;y<height;y++)
        XMemCpyStreaming_Cached((BYTE*)lr.pBits+(size_t)y*lr.Pitch,src+(size_t)y*src_pitch,width);
#elif defined(_XBOX) && defined(XDK_YUV_CONTIGUOUS_PLANES) && XDK_YUV_CONTIGUOUS_PLANES
    if (lr.Pitch==width && src_pitch==width) {
        if (((uintptr_t)lr.pBits & 127u) == 0 && (((size_t)width * height) & 127u) == 0) {
            size_t total = (size_t)width * height;
            for (size_t off = 0; off < total; off += 128) __dcbz128((int)off, lr.pBits);
        }
        XMemCpy(lr.pBits,src,(size_t)width*height);
    } else {
        const bool dcbz_ok = (((uintptr_t)lr.pBits & 127u) == 0) && ((lr.Pitch & 127) == 0) && ((width & 127) == 0);
        for (y=0;y<height;y++) {
            BYTE *dst_row = (BYTE*)lr.pBits+(size_t)y*lr.Pitch;
            const BYTE *src_row = src+(size_t)y*src_pitch;
            if (y + 2 < height) {
                const BYTE *pf = src + (size_t)(y + 2) * src_pitch;
                for (int px = 0; px < width; px += 128) __dcbt(px, pf);
            }
            if (dcbz_ok) {
                for (int dx = 0; dx < width; dx += 128) __dcbz128(dx, dst_row);
            }
            XMemCpy(dst_row,src_row,width);
        }
    }
#else
    if (lr.Pitch==width && src_pitch==width) XMemCpy(lr.pBits,src,(size_t)width*height);
    else for (y=0;y<height;y++)
        XMemCpy((BYTE*)lr.pBits+(size_t)y*lr.Pitch,src+(size_t)y*src_pitch,width);
#endif
    if (cost && cost->verify) for (y=0;y<height;y++)
        if (memcmp((BYTE*)lr.pBits+(size_t)y*lr.Pitch,src+(size_t)y*src_pitch,width))
            cost->mismatch_rows++;
    if (cost) { copied=gfx_now_us();cost->copy_us+=(DWORD)(copied-t);t=copied; }
    bool ok=SUCCEEDED(texture->UnlockRect(0)) && (!cost || !cost->mismatch_rows);
    if (cost) cost->lock_us+=(DWORD)(gfx_now_us()-t); /* includes coherency work */
    return ok;
}

bool gfx_cached_upload(D3DTexture *texture,const BYTE *src,int src_pitch,
                       int width,int height,struct gfx_copy_cost *cost)
{ return gfx_cached_upload_impl(texture,src,src_pitch,width,height,cost,false); }

bool gfx_cached_upload_prevalidated(D3DTexture *texture,const BYTE *src,int src_pitch,
                                    int width,int height,struct gfx_copy_cost *cost)
{ return gfx_cached_upload_impl(texture,src,src_pitch,width,height,cost,true); }

bool gfx_cached_selftest(D3DDevice *d)
{
    /* Native GPU readback, twice on the SAME texture: detects stale CPU/GPU
     * cache views as well as format/layout failure. Cold path only, no Present.
     * Host fixtures do not stand in for this test. */
    static int result;
    D3DTexture *input=NULL,*readback=NULL;
    BYTE source[16*16];
    bool ok=true;
    int pass;
    if (result) return result>0;
    if (FAILED(d->CreateTexture(16,16,1,D3DUSAGE_CPU_CACHED_MEMORY,D3DFMT_LIN_L8,0,&input,NULL)) ||
        FAILED(d->CreateTexture(32,32,1,0,D3DFMT_A8R8G8B8,0,&readback,NULL))) ok=false;
    for (pass=0;ok && pass<2;pass++) {
        int value=pass?224:32;
        memset(source,value,sizeof(source));
        ok=gfx_cached_upload(input,source,16,16,16,NULL);
        if (!ok) break;
        d->SetTexture(0,input);
        gfx_draw_rect(d,GFX_SHADER_RGB,0,0,UI_LOGICAL_WIDTH,UI_LOGICAL_HEIGHT);
        d->SetTexture(0,NULL);
        /* Insert after unbind, as required for the next off-owner lock. */
        d->InsertFence();
        d->Resolve(D3DRESOLVE_RENDERTARGET0,NULL,readback,NULL,0,0,NULL,1.0f,0,NULL);
        DWORD fence=d->InsertFence();gfx_wait_fence(d,fence);
        D3DLOCKED_RECT lr;ZeroMemory(&lr,sizeof(lr));
        if (FAILED(readback->LockRect(0,&lr,NULL,D3DLOCK_READONLY))) { ok=false;break; }
        if (!lr.pBits || lr.Pitch<32*4) ok=false;
        for (int probe=1;ok && probe<=3;probe++) {
            /* Resolve requires a TILED, 4KB-aligned destination in this SDK.
             * LockRect does not untile: address probes with the real XG helper. */
            BYTE *pixel=(BYTE*)lr.pBits+(size_t)XGAddress2DTiledOffset(probe*8,probe*8,32,4)*4;
            int matches=0;
            for (int channel=0;channel<4;channel++) {
                if (abs((int)pixel[channel]-value)<=1) matches++;
            }
            if (matches<3) ok=false; /* X8 render target alpha is unspecified */
        }
        readback->UnlockRect(0);
    }
    d->SetTexture(0,NULL);d->BlockUntilIdle();
    if (input) input->Release();if (readback) readback->Release();
    result=ok?1:-1;
    const char *report=ok?"PASS: native cached L8 -> GPU RGB -> tiled Resolve -> CPU; two patterns, six probes\n":
                           "FAIL: cached texture GPU selftest; use legacy upload\n";
    OutputDebugStringA(report);
    if (storage_dir()) storage_write("gpu-cached-selftest.txt",report,strlen(report));
    return ok;
}

/* ------------------------------------------------------------ UI */

/* Small once-per-second telemetry texture, measured from displayed lines.
 * Double-buffered so 1 Hz updates and mode switches never block or drop behind
 * the active frame's GPU fence. */
static canvas_t overlay_canvas;
static D3DTexture *overlay_tex[2];
static DWORD overlay_fence[2];
static int overlay_w[2], overlay_h[2];
static int overlay_active;
static bool overlay_deferred;
static D3DTexture *mouse_indicator;
static bool mouse_indicator_failed;
static int mouse_indicator_width,mouse_indicator_height;
static void gfx_mouse_clear(void)
{
    if (mouse_indicator) {
        mouse_indicator->Release();
        mouse_indicator = NULL;
    }
    mouse_indicator_failed = false;
}
bool gfx_overlay_deferred(void) { return overlay_deferred; }
void gfx_draw_hud_rect(D3DDevice *d,float x0,float y0,float x1,float y1)
{
    const int keys[]={D3DRS_ALPHABLENDENABLE,D3DRS_SRCBLEND,D3DRS_DESTBLEND,D3DRS_BLENDOP,D3DRS_SEPARATEALPHABLENDENABLE};
    const DWORD values[]={TRUE,D3DBLEND_SRCALPHA,D3DBLEND_INVSRCALPHA,D3DBLENDOP_ADD,FALSE};
    DWORD previous[5];
    for(int i=0;i<5;i++){d->GetRenderState((D3DRENDERSTATETYPE)keys[i],previous+i);d->SetRenderState((D3DRENDERSTATETYPE)keys[i],values[i]);}
    gfx_draw_layout_rect(d,GFX_SHADER_RGBA,x0,y0,x1,y1);
    for(int i=0;i<5;i++)d->SetRenderState((D3DRENDERSTATETYPE)keys[i],previous[i]);
}
void gfx_mouse_draw(D3DDevice *d)
{
    int mode=ui_mouse_hud_mode();
    if(mode==2 || !input_mouse_active() || (input_desktop_snapshot()&3u)!=0 || gfx_system_ui_active() || mouse_indicator_failed)return;
    if(!mouse_indicator) {
        const char *text=ui_translate(mode==1?"Desktop: Y Keyboard / R3 Actions":"Desktop Mode");
        int width=((font_text_width(FONT_REGULAR,18,text)+16+63)/64)*64;
        if(width<64)width=64;if(width>384)width=384;
        canvas_t label;
        if(!cv_init(&label,width,32)){mouse_indicator_failed=true;input_mouse_indicator_available(false);return;}
        cv_fill(&label,0,0,width,32,mode==1?0xFF000000:0xFF20271F);
        font_draw_fit(&label,FONT_REGULAR,18,8,23,width-16,mode==1?0xFFFFFFFF:ui_theme_accent(),text);
        if(mode==1)for(int i=0;i<width*32;i++) {
            unsigned coverage=label.px[i]&255;
            label.px[i]=(coverage<<24)|0x00F2F5F3u;
        }
        if(FAILED(d->CreateTexture(width,32,1,0,D3DFMT_LIN_A8R8G8B8,0,&mouse_indicator,NULL)) ||
            !gfx_upload(mouse_indicator,label.px,width*4,width*4,32)) {
            if(mouse_indicator)mouse_indicator->Release();mouse_indicator=NULL;mouse_indicator_failed=true;input_mouse_indicator_available(false);
        } else {mouse_indicator_width=width;mouse_indicator_height=32;}
        cv_free(&label);
    }
    if(mouse_indicator) {
        int right=gfx_layout_width()-16;
        d->SetTexture(0,mouse_indicator);gfx_draw_hud_rect(d,(float)(right-mouse_indicator_width),(float)(704-mouse_indicator_height),(float)right,704);d->SetTexture(0,NULL);
    }
}

static int overlay_acquire_slot(void)
{
    if (!overlay_tex[overlay_active] || !gfx_fence_pending(overlay_fence[overlay_active]))
        return overlay_active;
    int spare = overlay_active ^ 1;
    if (!overlay_tex[spare] || !gfx_fence_pending(overlay_fence[spare]))
        return spare;
    return -1;
}

void gfx_overlay_clear(D3DDevice *d);

static bool overlay_prepare_slot(D3DDevice *d, int slot, int width, int height)
{
    if (overlay_canvas.px && (overlay_canvas.w != width || overlay_canvas.h != height)) {
        cv_free(&overlay_canvas);
        overlay_canvas.w = overlay_canvas.h = 0;
    }
    if (!overlay_canvas.px && !cv_init(&overlay_canvas, width, height)) {
        if (!overlay_tex[0] && !overlay_tex[1]) gfx_overlay_clear(d);
        return false;
    }
    if (overlay_tex[slot] && (overlay_w[slot] != width || overlay_h[slot] != height)) {
        overlay_tex[slot]->Release();
        overlay_tex[slot] = NULL;
        overlay_fence[slot] = 0;
        overlay_w[slot] = overlay_h[slot] = 0;
    }
    if (!overlay_tex[slot] && FAILED(d->CreateTexture(width, height, 1, 0, D3DFMT_LIN_A8R8G8B8, 0, &overlay_tex[slot], NULL))) {
        overlay_tex[slot] = NULL;
        if (!overlay_tex[slot ^ 1]) gfx_overlay_clear(d);
        return false;
    }
    return true;
}

void gfx_overlay_clear(D3DDevice *d)
{
    for (int k = 0; k < 2; k++) {
        if (overlay_fence[k]) gfx_wait_fence(d, overlay_fence[k]);
        overlay_fence[k] = 0;
        if (overlay_tex[k]) overlay_tex[k]->Release();
        overlay_tex[k] = NULL;
        overlay_w[k] = overlay_h[k] = 0;
    }
    overlay_active = 0;
    overlay_deferred = false;
    if (overlay_canvas.px) cv_free(&overlay_canvas);
    overlay_canvas.w = overlay_canvas.h = 0;
}

void gfx_hud_pixels(uint32_t *pixels,int width,int height)
{
    for(int i=0;i<width*height;i++) {
        unsigned coverage=pixels[i]&255;
        unsigned background=(184*(255-coverage)+127)/255;
        unsigned alpha=coverage+background;
        unsigned r=(242*coverage+23*background+alpha/2)/alpha;
        unsigned g=(245*coverage+31*background+alpha/2)/alpha;
        unsigned b=(243*coverage+29*background+alpha/2)/alpha;
        pixels[i]=(alpha<<24)|(r<<16)|(g<<8)|b;
    }
}
bool gfx_overlay_update(const struct overlay_telemetry *t)
{
    D3DDevice *d = dev; /* Caller already holds ownership. */
    overlay_deferred = false;
    if (gfx_system_ui_active()) { overlay_deferred = true; return true; }
    if (!t || t->mode <= OVERLAY_OFF) return true;
    int width = 0, height = 0, lw = gfx_layout_width();
    overlay_measure_panel(t, lw, &width, &height);
    if (width <= 0 || height <= 0) return true;
    int slot = overlay_acquire_slot();
    if (slot < 0) { overlay_deferred = true; return true; }
    if (!overlay_prepare_slot(d, slot, width, height)) return false;
    overlay_render_panel(&overlay_canvas, t, lw);
    if (!gfx_upload(overlay_tex[slot], overlay_canvas.px, width * 4, width * 4, height)) {
        overlay_tex[slot]->Release();
        overlay_tex[slot] = NULL;
        overlay_fence[slot] = 0;
        overlay_w[slot] = overlay_h[slot] = 0;
        return false;
    }
    overlay_w[slot] = width;
    overlay_h[slot] = height;
    overlay_active = slot;
    return true;
}

bool gfx_overlay_set(const char *text)
{
    D3DDevice *d = dev; /* Caller already holds ownership. */
    overlay_deferred = false;
    if(gfx_system_ui_active()){overlay_deferred=true;return true;}
    const char *p = text;
    if(!text || !*text)return true;
    int lines=0,widest=0;
    for(const char *q=text;*q;) {
        char line[212];size_t n=0;
        while(*q && *q!='\n'){if(n+1<sizeof(line))line[n++]=*q;q++;}
        if(*q=='\n')q++;line[n]=0;lines++;
    }
    int font_size=lines<=5?22:lines<=9?20:18,step=lines<=5?30:lines<=9?26:24;
    for(const char *q=text;*q;) {
        char line[212];size_t n=0;
        while(*q && *q!='\n'){if(n+1<sizeof(line))line[n++]=*q;q++;}
        if(*q=='\n')q++;line[n]=0;
        int measured=font_text_width(FONT_REGULAR,(float)font_size,line);if(measured>widest)widest=measured;
    }
    /* Selected interface coordinates fit the backbuffer at either aspect.
     * Tiny fixed margins; no full-screen surface or layout work in draw(). */
    int lw=gfx_layout_width();
    int width=((widest+24+31)/32)*32,height=16+font_size+(lines-1)*step;
    if(width<64)width=64;if(width>lw-32)width=lw-32;if(height>688)height=688;
    int y=8+(int)font_ascent(FONT_REGULAR,(float)font_size);
    int slot = overlay_acquire_slot();
    if (slot < 0) { overlay_deferred = true; return true; }
    if (!overlay_prepare_slot(d, slot, width, height)) return false;
    /* Rasterize white glyph coverage first: canvas compositing intentionally
     * produces opaque pixels. Convert this mask to straight RGBA locally,
     * without changing the menu/font compositing contract. */
    cv_fill(&overlay_canvas, 0, 0, width, height, 0xFF000000);
    while (p && *p && y < height) {
        char line[212];
        size_t n = 0;
        while (*p && *p != '\n') { if (n + 1 < sizeof(line)) line[n++] = *p; p++; }
        if (*p == '\n') p++;
        line[n] = '\0';
        font_draw_fit(&overlay_canvas, FONT_REGULAR, (float)font_size, 12, y, width-24, 0xFFFFFFFF, line);
        y += step;
    }
    gfx_hud_pixels(overlay_canvas.px,width,height);
    cv_fill(&overlay_canvas,0,0,3,height,ui_theme_accent());
    if (!gfx_upload(overlay_tex[slot], overlay_canvas.px, width * 4, width * 4, height)) {
        overlay_tex[slot]->Release();
        overlay_tex[slot] = NULL;
        overlay_fence[slot] = 0;
        overlay_w[slot] = overlay_h[slot] = 0;
        return false;
    }
    overlay_w[slot] = width;
    overlay_h[slot] = height;
    overlay_active = slot;
    return true;
}

void gfx_overlay_draw(D3DDevice *d)
{
    D3DTexture *tex = overlay_tex[overlay_active];
    int w = overlay_w[overlay_active], h = overlay_h[overlay_active];
    if (!tex || w <= 0 || h <= 0) return;
    d->SetTexture(0, tex);
    gfx_draw_hud_rect(d, 16, 16, (float)(16 + w), (float)(16 + h));
    d->SetTexture(0, NULL);
}

void gfx_overlay_mark_used(DWORD fence)
{
    if (overlay_tex[overlay_active]) overlay_fence[overlay_active] = fence;
}

/* Two textures, so the CPU fills one while the GPU may still read the other. */
static D3DTexture *ui_tex[2];
static DWORD ui_fence[2];
static int ui_tex_width[2];
static int ui_next;

void gfx_release_ui_textures(void)
{
    D3DDevice *d = gfx_begin();
    int k;
    /* app.c calls this only after the connecting UI task is finished. The
     * video renderer shares this ownership lock. ui_present recreates lazily. */
    for (k = 0; k < 2; k++)
        if (ui_fence[k]) gfx_wait_fence(d,ui_fence[k]);
    d->BlockUntilIdle();
    gfx_stream_menu_reset(d);
    if(mouse_indicator)mouse_indicator->Release();
    mouse_indicator=NULL;mouse_indicator_failed=false;
    gfx_ui_release(d);
    for (k = 0; k < 2; k++) {
        if (ui_tex[k]) ui_tex[k]->Release();
        ui_tex[k] = NULL;
        ui_fence[k] = 0;
    }
    ui_next = 0;
    gfx_end();
}

/* Attempt / submitted / skipped accounting (src/ui/present_stats.h). A skip
 * keeps the redraw pending; menu loops retry without blocking. */
static struct ui_present_stats present_stats;
static void present_note(int outcome);
static void present_or_keep_pending(D3DDevice *d);

void ui_present(void)
{
    startup_cadence_note(CADENCE_UI_PRESENT);
    perf_ui_end();
    if(gfx_system_ui_active()){present_note(UI_PRESENT_SKIP_SYSTEM_UI);return;}
    if(!gfx_ui_ready()){present_note(UI_PRESENT_SKIP_NOT_READY);return;}
    DWORD now=GetTickCount();
    ui_draw_background_tick(now);
    ui_tab_motion_tick(now);
    canvas_t *c = ui_canvas();
    D3DDevice *d = gfx_begin();
    int command_count;
    if (ui_draw_commands(&command_count)) {
        if (gfx_ui_draw(d)) {
            gfx_ui_submitted(d->InsertFence());
            present_or_keep_pending(d);
            gfx_end();
            return;
        }
        /* Fail closed to the complete software frame, never a partial UI. */
        ui_focus_finish();
        ui_draw_software();
        ui_draw_enable(false);
        gfx_ui_release(d);
    }
    int k = ui_next;

    ui_next ^= 1;
    if(ui_tex[k] && ui_tex_width[k]!=c->w) {
        if(gfx_fence_pending(ui_fence[k])){present_note(UI_PRESENT_SKIP_FENCE);gfx_end();return;}
        ui_tex[k]->Release();
        ui_tex[k]=NULL;
        ui_fence[k]=0;
    }
    if (ui_tex[k] == NULL &&
        FAILED(d->CreateTexture(c->w, c->h, 1, 0, D3DFMT_LIN_A8R8G8B8, 0, &ui_tex[k], NULL))) {
        ui_tex[k] = NULL;
        present_note(UI_PRESENT_SKIP_ALLOC);
        gfx_end();
        return;
    }
    ui_tex_width[k]=c->w;
    if(gfx_fence_pending(ui_fence[k])){present_note(UI_PRESENT_SKIP_FENCE);gfx_end();return;}
    if (!gfx_upload(ui_tex[k], c->px, c->w * 4, c->w * 4, c->h)) {
        present_note(UI_PRESENT_SKIP_UPLOAD);
        gfx_end();
        return;
    }

    d->SetTexture(0, ui_tex[k]);
    int left,top,right,bottom;
    gfx_ui_viewport(c->w,c->h,backbuffer_width,backbuffer_height,&left,&top,&right,&bottom);
    if(left || top || right!=backbuffer_width || bottom!=backbuffer_height)
        d->Clear(0,NULL,D3DCLEAR_TARGET,0xff000000,1.0f,0);
    gfx_draw_rect(d,GFX_SHADER_RGB,
                  left*(float)GFX_WIDTH/backbuffer_width,top*(float)GFX_HEIGHT/backbuffer_height,
                  right*(float)GFX_WIDTH/backbuffer_width,bottom*(float)GFX_HEIGHT/backbuffer_height);
    d->SetTexture(0, NULL);
    ui_fence[k] = d->InsertFence();
    present_or_keep_pending(d);
    gfx_end();
}

extern "C" bool gfx_ui_present_pending(void)
{
    /* Guide closed over an idle menu: repaint once, without waiting for input. */
    if(!present_stats.pending && !gfx_system_ui_active() && InterlockedCompareExchange(&system_ui_overwrote,0,0)) {
        present_stats.pending=true;present_stats.pending_since_ms=GetTickCount();
    }
    return present_stats.pending || ((ui_tab_motion_active() || ui_draw_background_due(GetTickCount())) && !gfx_system_ui_active());
}
extern "C" void gfx_ui_present_stats(struct ui_present_stats *out) { *out = present_stats; }
static void present_note(int outcome) { ui_present_note(&present_stats, outcome, GetTickCount()); }
/* Present only while no system UI owns the screen. A frame drawn while the
 * Guide opened is not on screen: report it so the redraw stays pending. */
static void present_or_keep_pending(D3DDevice *d)
{
    if(!gfx_system_ui_active()) {
        d->Present(NULL, NULL, NULL, NULL);ui_focus_presented();
        InterlockedExchange(&system_ui_overwrote,0);
        present_note(UI_PRESENT_SUBMITTED);
    }
    else present_note(UI_PRESENT_DRAWN_HIDDEN);
}
