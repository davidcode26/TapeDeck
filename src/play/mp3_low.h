#pragma once
/*
 * An MP3's low notes only, in one channel: for whoever listens to a song without playing it (the workbench's prints look at
 * nothing above 3.6 kHz, at 8 kHz, in mono). Included behind minimp3's implementation, whose parts it uses.
 *
 * An MP3 is 32 bands side by side, 689 Hz wide at 44.1 kHz. Only the lowest are turned back into sound (8 of them, a quarter),
 * the two channels are laid together before the last and largest step, which is then done once and not twice, and of what
 * comes out every fourth sample is kept: nothing lies above half the new rate any more. Reading the bits, which no sum can
 * hurry, stays as it is.
 */
static void mp3low_imdct(float *grbuf, float *overlap, unsigned block_type, unsigned n_long, unsigned keep)
{
    static const float win[2][18] = {                        /* L3_imdct_gr's */
        { 0.99904822f,0.99144486f,0.97629601f,0.95371695f,0.92387953f,0.88701083f,0.84339145f,0.79335334f,0.73727734f,0.04361938f,0.13052619f,0.21643961f,0.30070580f,0.38268343f,0.46174861f,0.53729961f,0.60876143f,0.67559021f },
        { 1,1,1,1,1,1,0.99144486f,0.92387953f,0.79335334f,0,0,0,0,0,0,0.13052619f,0.38268343f,0.60876143f }
    };
    if (n_long > keep) n_long = keep;
    if (n_long) {
        L3_imdct36(grbuf, overlap, win[0], (int)n_long);
        grbuf += 18 * n_long;
        overlap += 9 * n_long;
    }
    if (keep == n_long) return;
    if (block_type == SHORT_BLOCK_TYPE) L3_imdct_short(grbuf, overlap, (int)(keep - n_long));
    else L3_imdct36(grbuf, overlap, win[block_type == STOP_BLOCK_TYPE], (int)(keep - n_long));
}
/* L3_decode, with the lowest `keep` bands of both channels as one in grbuf[0], and nothing in the others */
static void mp3low_l3(mp3dec_t *h, mp3dec_scratch_t *s, L3_gr_info_t *gr_info, int nch, int keep)
{
    for (int ch = 0; ch < nch; ch++) {
        const int limit = s->bs.pos + gr_info[ch].part_23_length;
        L3_decode_scalefactors(h->header, s->ist_pos[ch], &s->bs, gr_info + ch, s->scf, ch);
        L3_huffman(s->grbuf[ch], &s->bs, gr_info + ch, s->scf, limit);
    }
    if (HDR_TEST_I_STEREO(h->header)) L3_intensity_stereo(s->grbuf[0], s->ist_pos[1], gr_info, h->header);
    else if (HDR_IS_MS_STEREO(h->header)) L3_midside_stereo(s->grbuf[0], 576);
    for (int ch = 0; ch < nch; ch++, gr_info++) {
        int aa_bands = 31;
        const int n_long_bands = (gr_info->mixed_block_flag ? 2 : 0) << (int)(HDR_GET_MY_SAMPLE_RATE(h->header) == 2);
        if (gr_info->n_short_sfb) {
            aa_bands = n_long_bands - 1;
            L3_reorder(s->grbuf[ch] + n_long_bands * 18, s->syn[0], gr_info->sfbtab + gr_info->n_long_sfb);
        }
        L3_antialias(s->grbuf[ch], aa_bands < keep ? aa_bands : keep < 31 ? keep : 31);
        mp3low_imdct(s->grbuf[ch], h->mdct_overlap[ch], gr_info->block_type, (unsigned)n_long_bands, (unsigned)keep);
        L3_change_sign(s->grbuf[ch]);
    }
    float *a = s->grbuf[0];
    const float *b = s->grbuf[1];
    if (nch == 2) for (int i = 0; i < 18 * keep; i++) a[i] = (a[i] + b[i]) * 0.5f;
    memset(a + 18 * keep, 0, sizeof(float) * 18 * (size_t)(32 - keep));
}
/* Every how many samples one is kept, for sound at `hz`: what is left is at 11 kHz or above */
static int mp3low_every(int hz) { return hz >= 44100 ? 4 : hz >= 22050 ? 2 : 1; }
/* As mp3dec_decode_frame: one frame, which is all of mp3. The samples put to pcm, one channel at hz / mp3low_every(hz); 0 with
 * info->frame_bytes 0: it is none. pcm has room for a whole frame of one channel (1152). */
static int mp3low_frame(mp3dec_t *dec, const uint8_t *mp3, int mp3_bytes, int16_t *pcm, mp3dec_frame_info_t *info)
{
    int i = 0, frame_size = 0;
    mp3dec_scratch_t *const s = MINIMP3_SCRATCH(dec);
    bs_t bs_frame[1];
    memset(s->ist_pos, 0, sizeof s->ist_pos);
    if (mp3_bytes > 4 && dec->header[0] == 0xff && hdr_compare(dec->header, mp3)) {
        frame_size = hdr_frame_bytes(mp3, dec->free_format_bytes) + hdr_padding(mp3);
        if (frame_size != mp3_bytes && (frame_size + HDR_SIZE > mp3_bytes || !hdr_compare(mp3, mp3 + frame_size))) frame_size = 0;
    }
    if (!frame_size) {
        memset(dec, 0, sizeof(mp3dec_t));
        i = mp3d_find_frame(mp3, mp3_bytes, &dec->free_format_bytes, &frame_size);
        if (!frame_size || i + frame_size > mp3_bytes) { info->frame_bytes = i; return 0; }
    }
    const uint8_t *hdr = mp3 + i;
    memcpy(dec->header, hdr, HDR_SIZE);
    info->frame_bytes = i + frame_size;
    info->frame_offset = i;
    info->channels = HDR_IS_MONO(hdr) ? 1 : 2;
    info->hz = hdr_sample_rate_hz(hdr);
    info->layer = 4 - HDR_GET_LAYER(hdr);
    info->bitrate_kbps = hdr_bitrate_kbps(hdr);
    if (info->layer != 3) return 0;
    bs_init(bs_frame, hdr + HDR_SIZE, frame_size - HDR_SIZE);
    if (HDR_IS_CRC(hdr)) get_bits(bs_frame, 16);
    const int main_data_begin = L3_read_side_info(bs_frame, s->gr_info, hdr);
    if (main_data_begin < 0 || bs_frame->pos > bs_frame->limit) { mp3dec_init(dec); return 0; }
    const int every = mp3low_every(info->hz), keep = 32 / every, all = (int)hdr_frame_samples(hdr);
    const int ok = L3_restore_reservoir(dec, bs_frame, s, main_data_begin);
    if (ok) {
        int16_t *to = pcm;
        for (int igr = 0; igr < (HDR_TEST_MPEG1(hdr) ? 2 : 1); igr++, to += 576) {
            memset(s->grbuf, 0, sizeof s->grbuf);
            mp3low_l3(dec, s, s->gr_info + igr * info->channels, info->channels, keep);
            mp3d_synth_granule(dec->qmf_state, s->grbuf[0], 18, 1, to, s->syn[0]);
        }
        for (int k = 0; k * every < all; k++) pcm[k] = pcm[k * every];
    }
    L3_save_reservoir(dec, s);
    return ok ? all / every : 0;
}
