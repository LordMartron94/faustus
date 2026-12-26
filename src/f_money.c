#include <nexus.h>

#include <faustus.h>

/*
The currencies of ISO 4217 by how many decimals their smallest unit has, each
list its codes with a space between. BGN and ANG are withdrawn and kept, for
history. The longest list is in two, for C89's limit on a string literal.
*/
#define FAUSTUS_CODES_0 "BIF CLP DJF GNF ISK JPY KMF KRW PYG RWF UGX UYI VND VUV XAF XOF XPF"

#define FAUSTUS_CODES_2_FIRST                                                                                                                        \
  "AED AFN ALL AMD ANG AOA ARS AUD AWG AZN BAM BBD BDT BGN BMD BND BOB BRL BSD BTN BWP BYN BZD CAD CDF CHF CNY COP CRC CUP "                         \
  "CVE CZK DKK DOP DZD EGP ERN ETB EUR FJD FKP GBP GEL GHS GIP GMD GTQ GYD HKD HNL HTG HUF IDR ILS INR IRR JMD KES KGS KHR "                         \
  "KPW KYD KZT LAK LBP LKR LRD"

#define FAUSTUS_CODES_2_SECOND                                                                                                                       \
  "LSL MAD MDL MGA MKD MMK MNT MOP MRU MUR MVR MWK MXN MYR MZN NAD NGN NIO NOK NPR NZD PAB PEN PGK PHP PKR PLN QAR RON RSD "                         \
  "RUB SAR SBD SCR SDG SEK SGD SHP SLE SOS SRD SSP STN SVC SYP SZL THB TJS TMT TOP TRY TTD TWD TZS UAH USD UYU UZS VED VES "                         \
  "WST XCD XCG YER ZAR ZMW ZWG"

#define FAUSTUS_CODES_3 "BHD IQD JOD KWD LYD OMR TND"

#define FAUSTUS_CODES_4 "CLF UYW"

#define FAUSTUS_CODE_LETTERS 3u
#define FAUSTUS_LETTER_BITS  8u

typedef struct FaustusMinorUnits {
  const char *codes;
  uint32      digits;
} FaustusMinorUnits;

static const FaustusMinorUnits faustus_money_units[] = {
    {FAUSTUS_CODES_2_FIRST, 2u}, {FAUSTUS_CODES_2_SECOND, 2u}, {FAUSTUS_CODES_0, 0u}, {FAUSTUS_CODES_3, 3u}, {FAUSTUS_CODES_4, 4u},
};

/* A currency is its three letters, the first highest. */
static FaustusCurrency f_money_pack(const char *code) {
  return ((FaustusCurrency)(byte)code[0] << (2u * FAUSTUS_LETTER_BITS)) | ((FaustusCurrency)(byte)code[1] << FAUSTUS_LETTER_BITS) |
         (FaustusCurrency)(byte)code[2];
}

static boolean f_money_digits_find(FaustusCurrency currency, uint32 *out_digits) {
  uint32 group;

  for (group = 0u; group < (uint32)NEXUS_ARRAY_SIZE_ELEMENTS(faustus_money_units); group++) {
    const char *code = faustus_money_units[group].codes;

    for (;;) {
      if (f_money_pack(code) == currency) {
        *out_digits = faustus_money_units[group].digits;

        return TRUE;
      }

      if (code[FAUSTUS_CODE_LETTERS] == '\0') {
        break;
      }

      code += FAUSTUS_CODE_LETTERS + 1u;
    }
  }

  return FALSE;
}

boolean faustus_money_currency_parse(const char *code, FaustusCurrency *out_currency) {
  FaustusCurrency currency;
  uint32          digits;

  if (nexus_strings_string_length_get_bounded(code, FAUSTUS_CURRENCY_CODE_CAPACITY) != FAUSTUS_CODE_LETTERS) {
    return FALSE;
  }

  currency = f_money_pack(code);

  if (!f_money_digits_find(currency, &digits)) {
    return FALSE;
  }

  *out_currency = currency;

  return TRUE;
}

void faustus_money_currency_write(FaustusCurrency currency, char out_code[FAUSTUS_CURRENCY_CODE_CAPACITY]) {
  out_code[0] = (char)(currency >> (2u * FAUSTUS_LETTER_BITS));
  out_code[1] = (char)(currency >> FAUSTUS_LETTER_BITS);
  out_code[2] = (char)currency;
  out_code[3] = '\0';
}

uint32 faustus_money_currency_digits(FaustusCurrency currency) {
  uint32  digits = 0u;
  boolean is_known;

  is_known = f_money_digits_find(currency, &digits);
  NEXUS_PROGRAM_PRECONDITION_ALWAYS(is_known, "faustus: not a currency");

  return digits;
}
