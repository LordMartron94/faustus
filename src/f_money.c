#include <nexus.h>

#include <faustus.h>

#include "./f_internal.h"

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

/* 10 to the power of a number of decimals, which is a currency's or a rate's. */
static int64 f_money_power(uint32 digits) {
  int64  power = 1;
  uint32 step;

  for (step = 0u; step < digits; step++) {
    power *= 10;
  }

  return power;
}

FaustusFault f_money_quotient_round(NexusInt128 scaled, NexusInt128 down, FaustusAmount *out_amount) {
  NexusInt128 quotient;
  NexusInt128 remainder;
  NexusInt128 doubled;
  boolean     is_exact;
  int64       result = 0;

  is_exact = nexus_int128_divide_modulo(scaled, down, &quotient, &remainder);

  /* Half a unit or more goes away from zero. The remainder has the sign of what was divided and is smaller than the divisor. */
  doubled  = nexus_int128_from_int64(0);
  is_exact = is_exact && nexus_int128_add(remainder, remainder, &doubled);

  if (is_exact && nexus_int128_compare(doubled, down) >= 0) {
    is_exact = nexus_int128_add(quotient, nexus_int128_from_int64(1), &quotient);
  } else if (is_exact) {
    NexusInt128 below = nexus_int128_from_int64(0);

    is_exact = nexus_int128_negate(down, &below);

    if (is_exact && nexus_int128_compare(doubled, below) <= 0) {
      is_exact = nexus_int128_subtract(quotient, nexus_int128_from_int64(1), &quotient);
    }
  }

  NEXUS_PROGRAM_INVARIANT_ALWAYS(is_exact, "faustus: a rounding left 128 bits");

  if (!nexus_int128_to_int64(quotient, &result)) {
    return FF_OVERFLOW;
  }

  *out_amount = result;

  return FF_NONE;
}

FaustusFault faustus_money_convert(FaustusAmount amount, const FaustusRate *rate, FaustusAmount *out_amount) {
  uint32      given  = faustus_money_currency_digits(rate->from);
  uint32      made   = faustus_money_currency_digits(rate->to);
  NexusInt128 up     = nexus_int128_from_int64(made > given ? f_money_power(made - given) : 1);
  NexusInt128 down   = nexus_int128_from_int64(f_money_power(FAUSTUS_RATE_SCALE + (given > made ? given - made : 0u)));
  NexusInt128 scaled = nexus_int128_from_int64(0);
  boolean     is_exact;

  /* The product of two 64-bit numbers fits 128 bits; scaled up it may not, and is then no 64-bit answer either. */
  is_exact = nexus_int128_multiply(nexus_int128_from_int64(amount), nexus_int128_from_int64(rate->value), &scaled);
  NEXUS_PROGRAM_INVARIANT_ALWAYS(is_exact, "faustus: a product of 64 bits left 128");

  if (!nexus_int128_multiply(scaled, up, &scaled)) {
    return FF_OVERFLOW;
  }

  return f_money_quotient_round(scaled, down, out_amount);
}

/* One part's share of the magnitude, rounded down, and the fraction it lost, as a part of the total weight. */
static void f_money_part_divide(uint64 magnitude, uint64 weight, NexusInt128 total, uint64 *out_share, NexusInt128 *out_remainder) {
  NexusInt128 scaled   = nexus_int128_from_int64(0);
  NexusInt128 quotient = nexus_int128_from_int64(0);
  boolean     is_exact;

  /* At most 2^63 times less than 2^64, which fits 128 bits with their sign; the quotient is at most the magnitude. */
  is_exact = nexus_int128_multiply(nexus_int128_from_uint64(magnitude), nexus_int128_from_uint64(weight), &scaled) &&
             nexus_int128_divide_modulo(scaled, total, &quotient, out_remainder) && nexus_int128_to_uint64(quotient, out_share);
  NEXUS_PROGRAM_INVARIANT_ALWAYS(is_exact, "faustus: a split left 128 bits");
}

FaustusFault faustus_money_apportion(FaustusAmount amount, const FaustusPart *parts, uint32 part_count, FaustusAmount *out_shares) {
  uint64      magnitude = amount < 0 ? (uint64)0u - (uint64)amount : (uint64)amount;
  uint64      left      = magnitude;
  NexusInt128 total     = nexus_int128_from_int64(0);
  uint32      index;
  uint32      other;
  boolean     is_exact = TRUE;

  for (index = 0u; index < part_count; index++) {
    is_exact = is_exact && nexus_int128_add(total, nexus_int128_from_uint64(parts[index].weight), &total);
  }

  NEXUS_PROGRAM_INVARIANT_ALWAYS(is_exact, "faustus: the weights of a split left 128 bits");
  NEXUS_PROGRAM_PRECONDITION_ALWAYS(nexus_int128_compare(total, nexus_int128_from_int64(0)) > 0, "faustus: a split with no weight");

  for (index = 0u; index < part_count; index++) {
    NexusInt128 remainder;
    uint64      share = 0u;

    f_money_part_divide(magnitude, parts[index].weight, total, &share, &remainder);
    left -= share;
    out_shares[index] = (FaustusAmount)share;
  }

  /*
  Fewer units are left than there are parts with a fraction. A part gets one when
  fewer parts than that stand before it.
  */
  for (index = 0u; index < part_count && left > 0u; index++) {
    NexusInt128 own;
    uint64      share  = 0u;
    uint64      before = 0u;

    f_money_part_divide(magnitude, parts[index].weight, total, &share, &own);

    for (other = 0u; other < part_count; other++) {
      NexusInt128 theirs;
      uint64      ignored = 0u;
      int32       order;

      f_money_part_divide(magnitude, parts[other].weight, total, &ignored, &theirs);
      order = nexus_int128_compare(theirs, own);

      if (order > 0 || (order == 0 && (f_id_precedes(parts[other].id, parts[index].id) ||
                                       (nexus_uint128_compare(parts[other].id, parts[index].id) && other < index)))) {
        before++;
      }
    }

    if (before < left) {
      /* The share as the division gave it, so that units already added to others change nothing. */
      out_shares[index] = (FaustusAmount)(share + 1u);
    }
  }

  /* The sign: a share is at most the magnitude, which only the smallest amount takes past the largest. */
  for (index = 0u; amount < 0 && index < part_count; index++) {
    out_shares[index] = (uint64)out_shares[index] > (uint64)INT64_MAX_VAL ? INT64_MIN_VAL : -out_shares[index];
  }

  return FF_NONE;
}
