/* USB descriptor layout for the xover speaker (V2-10a, ADR 0031). Shared by the descriptor
 * table and the class request handlers in xousb_idf.c. */
#ifndef XOUSB_DESC_H
#define XOUSB_DESC_H

#define XOUSB_ITF_AUDIO_CONTROL   0U
#define XOUSB_ITF_AUDIO_STREAMING 1U
#define XOUSB_ITF_TOTAL           2U
#define XOUSB_EP_AUDIO_OUT        0x01U
#define XOUSB_EP_AUDIO_FB         0x81U
#define XOUSB_ENT_INPUT_TERMINAL  0x01U
#define XOUSB_ENT_FEATURE_UNIT    0x02U
#define XOUSB_ENT_OUTPUT_TERMINAL 0x03U

#endif /* XOUSB_DESC_H */
