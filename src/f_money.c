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

typedef struct FaustusMinorUnits {
  const char *codes;
  uint32      digits;
} FaustusMinorUnits;

static const FaustusMinorUnits faustus_money_units[] = {
    {FAUSTUS_CODES_2_FIRST, 2u}, {FAUSTUS_CODES_2_SECOND, 2u}, {FAUSTUS_CODES_0, 0u}, {FAUSTUS_CODES_3, 3u}, {FAUSTUS_CODES_4, 4u},
};

/* Summary: a currency is its three letters, the first highest. */
static FaustusCurrency f_money_pack(const char *code) {
  return ((FaustusCurrency)(byte)code[0] << (2u * FAUSTUS_CURRENCY_LETTER_BITS)) | ((FaustusCurrency)(byte)code[1] << FAUSTUS_CURRENCY_LETTER_BITS) |
         (FaustusCurrency)(byte)code[2];
}

boolean f_money_digits_find(FaustusCurrency currency, uint32 *out_digits) {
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

uint32 faustus_money_currency_digits(FaustusCurrency currency) {
  uint32  digits = 0u;
  boolean is_known;

  is_known = f_money_digits_find(currency, &digits);
  NEXUS_PROGRAM_PRECONDITION(is_known, "faustus: not a currency");

  return digits;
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

  NEXUS_PROGRAM_INVARIANT(is_exact, "faustus: a rounding left 128 bits");

  if (!nexus_int128_to_int64(quotient, &result)) {
    return FF_OVERFLOW;
  }

  *out_amount = result;

  return FF_NONE;
}

FaustusFault faustus_money_convert(FaustusAmount amount, const FaustusRate *rate, FaustusAmount *out_amount) {
  uint32      given  = faustus_money_currency_digits(rate->from);
  uint32      made   = faustus_money_currency_digits(rate->to);
  NexusInt128 up     = nexus_int128_from_int64(made > given ? (int64)nexus_strings_decimal_unit(made - given) : 1);
  NexusInt128 down   = nexus_int128_from_int64((int64)nexus_strings_decimal_unit(FAUSTUS_RATE_SCALE + (given > made ? given - made : 0u)));
  NexusInt128 scaled = nexus_int128_from_int64(0);
  boolean     is_exact;

  /* The product of two 64-bit numbers fits 128 bits; scaled up it may not, and is then no 64-bit answer either. */
  is_exact = nexus_int128_multiply(nexus_int128_from_int64(amount), nexus_int128_from_int64(rate->value), &scaled);
  NEXUS_PROGRAM_INVARIANT(is_exact, "faustus: a product of 64 bits left 128");

  if (!nexus_int128_multiply(scaled, up, &scaled)) {
    return FF_OVERFLOW;
  }

  return f_money_quotient_round(scaled, down, out_amount);
}

FaustusFault faustus_money_convert_into(FaustusAmount amount, FaustusCurrency from, FaustusCurrency into, const FaustusRate *rates, uint32 rate_count,
                                        FaustusAmount *out_amount) {
  uint32 index;

  if (from == into || amount == 0) {
    *out_amount = amount;

    return FF_NONE;
  }

  for (index = rate_count; index > 0u; index--) {
    if (rates[index - 1u].from == from && rates[index - 1u].to == into) {
      return faustus_money_convert(amount, &rates[index - 1u], out_amount);
    }
  }

  return FF_CURRENCY_UNKNOWN;
}

/* Summary: TRUE when the part at `first` gets a unit left over before that at `second`: the larger fraction, then the smaller ID. */
static boolean f_money_fraction_precedes(const NexusInt128 *fractions, const FaustusPart *parts, uint32 first, uint32 second) {
  int32     order = nexus_int128_compare(fractions[first], fractions[second]);
  NexusUUID one   = parts[first].id;
  NexusUUID other = parts[second].id;

  if (order != 0) {
    return order > 0;
  }

  if (!nexus_uint128_compare(one, other)) {
    return nexus_identity_uuid_precedes(one, other);
  }

  return first < second;
}

FaustusFault faustus_money_apportion(FaustusAmount amount, const FaustusPart *parts, uint32 part_count, FaustusAmount *out_shares) {
  NexusInt128    total = nexus_int128_from_int64(0);
  NexusInt128   *fractions;
  NexusDataArena arena;
  FaustusAmount  left = amount;
  FaustusAmount  unit = amount < 0 ? -1 : 1;
  uint32         last = part_count;
  uint32         index;
  boolean        is_exact = TRUE;

  for (index = 0u; index < part_count; index++) {
    is_exact = is_exact && nexus_int128_add(total, nexus_int128_from_uint64(parts[index].weight), &total);
  }

  NEXUS_PROGRAM_PRECONDITION(is_exact && nexus_int128_compare(total, nexus_int128_from_int64(0)) > 0,
                             "faustus: an amount is split by parts with weight");

  nexus_data_arena_initialize(&arena);
  fractions = (NexusInt128 *)nexus_data_arena_allocate(&arena, (uint_large)part_count * NEXUS_SIZEOF(*fractions));

  for (index = 0u; index < part_count; index++) {
    NexusInt128 product  = nexus_int128_from_int64(0);
    NexusInt128 quotient = nexus_int128_from_int64(0);

    /* A 64-bit amount times a 64-bit weight fits 128 bits, and a share is no larger than the amount. */
    is_exact = nexus_int128_multiply(nexus_int128_from_int64(amount), nexus_int128_from_uint64(parts[index].weight), &product) &&
               nexus_int128_divide_modulo(product, total, &quotient, &fractions[index]) && nexus_int128_to_int64(quotient, &out_shares[index]);

    /* A fraction has the sign of the amount; what counts is its size. */
    if (is_exact && amount < 0) {
      is_exact = nexus_int128_negate(fractions[index], &fractions[index]);
    }

    NEXUS_PROGRAM_INVARIANT(is_exact, "faustus: a share left 128 bits");
    left -= out_shares[index];
  }

  /* Fewer units are left than there are parts: one each, in order of their fractions. */
  for (;;) {
    uint32 next = part_count;

    if (left == 0) {
      break;
    }

    for (index = 0u; index < part_count; index++) {
      if ((last == part_count || f_money_fraction_precedes(fractions, parts, last, index)) &&
          (next == part_count || f_money_fraction_precedes(fractions, parts, index, next))) {
        next = index;
      }
    }

    NEXUS_PROGRAM_INVARIANT_ALWAYS(next < part_count, "faustus: a unit left over found no part");
    out_shares[next] += unit;
    left -= unit;
    last = next;
  }

  nexus_data_arena_release(&arena);

  return FF_NONE;
}
