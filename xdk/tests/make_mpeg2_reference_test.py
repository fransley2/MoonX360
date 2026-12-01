"""Generate a desktop arithmetic comparison with this tree's FFmpeg C IDCT."""
from pathlib import Path
import sys

root = Path(__file__).resolve().parents[2]
xdk = root / "xdk"
codec = xdk / "deps/XBMC-360/libraries/ffmpeg/libavcodec"
dsp = xdk / "ffmpeg_xbox"
text = (codec / "simple_idct_template.c").read_text(encoding="utf-8")
reference = text[text.index("#undef W1"):text.index("void FUNC(ff_simple_idct)(")]
native = (dsp / "mpeg2_vmx.cpp").read_text(encoding="utf-8")
motion = native[native.index("/* Rounded half-pixel"):native.index("unsigned ff_xbox_mpeg2_flags;")]
protocol = (xdk / "deps/moonlight-common-c/src/Mpeg2Sdp.h").as_posix()
emulation = (xdk / "tests/mpeg2_vmx_emulation.h").as_posix()
out = f'#include "{emulation}"\n#include "{protocol}"\n'
out += """
#define BIT_DEPTH 8
#define FUNC(n) n ## _8
#define MUL16(a,b) ((a)*(b))
#define MAC16(a,b,c) ((a)+=(b)*(c))
#define HAVE_FAST_64BIT 0
static uint64_t xm_read64(const void *p) { uint64_t v;memcpy(&v,p,8);return v; }
#define AV_RN64A(p) xm_read64(p)
"""
out += reference
out += (dsp / "mpeg2_idct_vmx.h").read_text(encoding="utf-8")
header = (dsp / "mpeg2_vmx.h").read_text(encoding="utf-8")
enum = header[header.index("enum { XBOX_MPEG2_IDCT"):header.index("extern unsigned ff_xbox_mpeg2_flags;")]
out += """
typedef void (*op_pixels_func)(uint8_t *,const uint8_t *,ptrdiff_t,int);
""" + enum
out += motion + (dsp / "mpeg2_vmx_verify.h").read_text(encoding="utf-8")
out += r"""
int main()
{
    const char *accept[]={
        "v=0\r\na=rtpmap:98 MPV/90000\r\n",
        "a=rtpmap:110 mpeg2/90000\t\n",
        "a=rtpmap:32 MPEG-2/90000"
    };
    const char *reject[]={
        "", "a=rtpmap:99 PYROWAVE/90000\r\n", "a=x-ss-video:MPV/90000\n",
        "a=rtpmap:98 MPV/900000\n", "a=rtpmap:128 MPEG2/90000",
        "a=rtpmap:98 not-MPV/90000", "a=rtpmap:98 MPEG-2/90000/2",
        "a=rtpmap:98 MPV/90000x", "a=rtpmap:98 MPV/8000"
    };
    for(unsigned i=0;i<sizeof(accept)/sizeof(accept[0]);i++) if(!hasMpeg2RtpDeclaration(accept[i])) return 2;
    for(unsigned i=0;i<sizeof(reject)/sizeof(reject[0]);i++) if(hasMpeg2RtpDeclaration(reject[i])) return 3;
    const unsigned want=XBOX_MPEG2_IDCT|XBOX_MPEG2_DC|XBOX_MPEG2_MC|XBOX_MPEG2_IDCT_SMALL|XBOX_MPEG2_CLEAR;
    unsigned passed=ff_xbox_mpeg2_validate(want);
    printf("MPEG-2 RTSP 12/12 checks, pixel kernels mask=%u/%u\n",passed,want);
    if(passed!=want) return 1;
    /* The small passes are only granted with the VMX IDCT; the local reader only with the coefficient table. */
    if(ff_xbox_mpeg2_validate(XBOX_MPEG2_IDCT_SMALL)!=0) return 4;
    if(ff_xbox_mpeg2_validate(XBOX_MPEG2_READER)!=0) return 5;
    if(ff_xbox_mpeg2_validate(XBOX_MPEG2_READER|XBOX_MPEG2_COEF)!=(XBOX_MPEG2_READER|XBOX_MPEG2_COEF)) return 6;
    printf("v0.6.1 flags: small IDCT and vector clear PASS; reader requires coefficient table PASS\n");
    return 0;
}
"""
Path(sys.argv[1]).write_text(out, encoding="utf-8", newline="\n")
