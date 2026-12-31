#ifndef DCS_H
#define DCS_H
#include <stdint.h>
enum DCS_CodeType_t { CODE_TYPE_OFF = 0, CODE_TYPE_CONTINUOUS_TONE, CODE_TYPE_DIGITAL, CODE_TYPE_REVERSE_DIGITAL };
typedef enum DCS_CodeType_t DCS_CodeType_t;
enum { CTCSS_COUNT = 50, DCS_COUNT = 104 };
extern const uint16_t CTCSS_Options[CTCSS_COUNT];
extern const uint16_t DCS_Options[DCS_COUNT];
uint32_t DCS_GetGolayCodeWord(DCS_CodeType_t CodeType, uint8_t Option);
uint8_t DCS_GetCdcssCode(uint32_t Code);
uint8_t DCS_GetCtcssCode(int Code);
#endif
