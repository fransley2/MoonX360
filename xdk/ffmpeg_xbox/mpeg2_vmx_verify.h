/* The console and host model share these reference comparisons. */
static unsigned xm_test_random(unsigned *state)
{
    *state=*state*1664525u+1013904223u;
    return *state;
}

/* small_values: cases mostly in the range where the single-multiply passes run, many on the +-282 edge (281, 282,
 * 283 and their negatives); try_single: through the XBOX_MPEG2_IDCT_SMALL entry. Both kinds of pass and the switch
 * between them are compared with FFmpeg's C. */
static int16_t xm_test_small_value(unsigned value)
{
    static const int16_t edge[]={281,282,283,-281,-282,-283,0,1,-1,140,-140,2047,-2048};
    switch (value%4) {
    case 0: return edge[(value>>2)%(sizeof(edge)/sizeof(edge[0]))];
    case 1: return (int16_t)((int)((value>>2)%565)-282);
    case 2: return (int16_t)((int)((value>>2)%601)-300);
    default: return (int16_t)((int)((value>>2)&4095)-2048);
    }
}

static bool xm_check_idct(bool dc,unsigned *state,bool small_values=false,bool try_single=false)
{
    XM_ALIGNED int16_t block[64],reference[64];
    XM_ALIGNED uint8_t expected[128],actual[128];
    const int cases=dc?8192:2000;
    for (int n=0;n<cases;n++) {
        memset(block,0,sizeof(block));
        if (dc) {
            block[0]=(int16_t)((n>>1)-2048);
            block[63]=(int16_t)(n&1);
        } else {
            for (int k=0;k<64;k++) {
                unsigned value=xm_test_random(state)>>16;
                if ((n%5==0) || (k<32 && value%7==0) || k==0)
                    block[k]=small_values?xm_test_small_value(value):(int16_t)((value&4095)-2048);
            }
            if (n%5) block[63]=(int16_t)(n&1);
        }
        for (int add=0;add<2;add++) {
            memcpy(reference,block,sizeof(block));
            for (unsigned k=0;k<sizeof(expected);k++)
                expected[k]=(uint8_t)(xm_test_random(state)>>24);
            memcpy(actual,expected,sizeof(expected));
            if (add) ff_simple_idct_add_8(expected,16,reference);
            else ff_simple_idct_put_8(expected,16,reference);
            if (dc) {
                int used=add?xm_dc_add(actual,16,block):xm_dc_put(actual,16,block);
                if (!used) return false;
            } else {
                xm_idct_any(actual,16,block,add,try_single?1:0);
            }
            if (memcmp(expected,actual,sizeof(actual))) return false;
        }
    }
    return true;
}

static bool xm_check_clear(void)
{
    XM_ALIGNED int16_t blocks[6*64+16];
    static const int starts[]={0,1,8};   /* aligned, the memset fallback, aligned again */
    for (int s=0;s<3;s++) {
        const int start=starts[s];
        for (int i=0;i<6*64+16;i++) blocks[i]=(int16_t)(0x5A5A+i);
        xm_clear_blocks(blocks+start);
        for (int i=0;i<6*64+16;i++) {
            const bool inside=i>=start && i<start+6*64;
            if (blocks[i]!=(inside?0:(int16_t)(0x5A5A+i))) return false;
        }
    }
    return true;
}

static bool xm_check_motion(unsigned *state)
{
    XM_ALIGNED uint8_t src[20*64],expected[20*64],actual[20*64];
    for (int trial=0;trial<64;trial++) {
        const int start=trial%16, dst_start=(trial/4)%16;
        for (unsigned i=0;i<sizeof(src);i++) src[i]=(uint8_t)(xm_test_random(state)>>24);
        for(int size=0;size<2;size++) for(int pos=0;pos<4;pos++) for(int avg=0;avg<2;avg++) {
            const int width=size?8:16;
            const int height=1+trial%16;
            const int x=pos&1,y=(pos>>1)*64;
            memset(expected,0x51,sizeof(expected));
            memcpy(actual,expected,sizeof(expected));
            for (int row=0;row<height;row++) for (int col=0;col<width;col++) {
                const uint8_t *p=src+start+64*row+col;
                int value=(*p+p[x]+p[y]+p[x+y]+2)/4;
                expected[dst_start+64*row+col]=(uint8_t)(avg?(value+0x51+1)/2:value);
            }
            (avg?xm_avg:xm_put)[size][pos](actual+dst_start,src+start,64,height);
            if (memcmp(actual,expected,sizeof(actual))) return false;
        }
    }
    return true;
}

unsigned ff_xbox_mpeg2_validate(unsigned requested)
{
    static unsigned tested,passed;
    unsigned state=0x4D504732u;
    const unsigned missing=requested & ~tested;
    if ((missing & XBOX_MPEG2_IDCT) && xm_check_idct(false,&state)) passed|=XBOX_MPEG2_IDCT;
    if ((missing & XBOX_MPEG2_DC) && xm_check_idct(true,&state)) passed|=XBOX_MPEG2_DC;
    if ((missing & XBOX_MPEG2_MC) && xm_check_motion(&state)) passed|=XBOX_MPEG2_MC;
    /* The single-multiply passes: small-range blocks first, then the usual full-range ones through the same
     * entry (they must fall back to the split passes). */
    if ((missing & XBOX_MPEG2_IDCT_SMALL) && xm_check_idct(false,&state,true,true) && xm_check_idct(false,&state,true,true) &&
        xm_check_idct(false,&state,false,true))
        passed|=XBOX_MPEG2_IDCT_SMALL;
    if ((missing & XBOX_MPEG2_CLEAR) && xm_check_clear()) passed|=XBOX_MPEG2_CLEAR;
    /* Control flow on FFmpeg's own tables (host fixture mpeg2-coef: every block compared with FFmpeg's C); the
     * offline benchmark compares whole pictures. */
    if (missing & XBOX_MPEG2_COEF) passed|=XBOX_MPEG2_COEF;
    if (missing & XBOX_MPEG2_READER) passed|=XBOX_MPEG2_READER;
    /* Control flow only, no kernel of its own: whole-picture hashes in the
     * offline benchmark compare it with the general path. */
    if (missing & XBOX_MPEG2_DIRECT) passed|=XBOX_MPEG2_DIRECT;
    tested|=requested;
    unsigned granted=requested & passed;
    if (!(granted & XBOX_MPEG2_COEF)) granted&=~XBOX_MPEG2_READER;      /* the local reader needs the table's blocks */
    if (!(granted & XBOX_MPEG2_IDCT)) granted&=~XBOX_MPEG2_IDCT_SMALL;  /* the small passes live in the VMX IDCT */
    return granted;
}
