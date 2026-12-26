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

/* 10 to the power of a number of decimals, which is a currency's or a rate's. */
static int64 f_money_power(uint32 digits) {
  int64  power = 1;
  uint32 step;

  for (step = 0u; step < digits; step++) {
    power *= 10;
  }

  return power;
}

FaustusFault faustus_money_convert(FaustusAmount amount, const FaustusRate *rate, FaustusAmount *out_amount) {
  uint32      given  = faustus_money_currency_digits(rate->from);
  uint32      made   = faustus_money_currency_digits(rate->to);
  NexusInt128 up     = nexus_int128_from_int64(made > given ? f_money_power(made - given) : 1);
  NexusInt128 down   = nexus_int128_from_int64(f_money_power(FAUSTUS_RATE_SCALE + (given > made ? given - made : 0u)));
  NexusInt128 scaled = nexus_int128_from_int64(0);
  NexusInt128 quotient;
  NexusInt128 remainder;
  NexusInt128 doubled;
  boolean     is_exact;
  int64       result = 0;

  /* The product of two 64-bit numbers fits 128 bits; scaled up it may not, and is then no 64-bit answer either. */
  is_exact = nexus_int128_multiply(nexus_int128_from_int64(amount), nexus_int128_from_int64(rate->value), &scaled);
  NEXUS_PROGRAM_INVARIANT_ALWAYS(is_exact, "faustus: a product of 64 bits left 128");

  if (!nexus_int128_multiply(scaled, up, &scaled)) {
    return FF_OVERFLOW;
  }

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

/* What a part gets of the units left over: the fraction rounding cut off it, then its ID and its place. */
typedef struct FaustusFraction {
  NexusInt128 size;
  NexusUUID   id;
  uint32      place;
} FaustusFraction;

/* TRUE when `first` is served before `second`: the larger fraction, then the smaller ID, then the earlier part. */
static boolean f_money_fraction_precedes(const FaustusFraction *first, const FaustusFraction *second) {
  int32 order = nexus_int128_compare(first->size, second->size);

  if (order != 0) {
    return order > 0;
  }

  if (first->id.hi != second->id.hi) {
    return first->id.hi < second->id.hi;
  }

  if (first->id.lo != second->id.lo) {
    return first->id.lo < second->id.lo;
  }

  return first->place < second->place;
}

FaustusFault faustus_money_apportion(FaustusAmount amount, const FaustusPart *parts, uint32 part_count, FaustusAmount *out_shares) {
  NexusDataArena   arena;
  FaustusFraction *fractions;
  uint64           total = 0u;
  int64            left  = amount;
  int64            unit  = amount < 0 ? -1 : 1;
  uint32           index;

  for (index = 0u; index < part_count; index++) {
    if (parts[index].weight > UINT64_MAX_VAL - total) {
      return FF_OVERFLOW;
    }

    total += parts[index].weight;
  }

  NEXUS_PROGRAM_PRECONDITION_ALWAYS(total > 0u, "faustus: an amount is split by weights");

  nexus_data_arena_initialize(&arena);
  fractions = (FaustusFraction *)nexus_data_arena_allocate(&arena, (uint_large)part_count * NEXUS_SIZEOF(*fractions));

  for (index = 0u; index < part_count; index++) {
    NexusInt128 product = nexus_int128_from_int64(0);
    NexusInt128 share   = nexus_int128_from_int64(0);
    boolean     is_exact;

    /* 64 bits of amount by 64 of weight fit 128, and a share is no larger than the amount. */
    is_exact = nexus_int128_multiply(nexus_int128_from_int64(amount), nexus_int128_from_uint64(parts[index].weight), &product);
    is_exact = is_exact && nexus_int128_divide_modulo(product, nexus_int128_from_uint64(total), &share, &fractions[index].size);

    if (amount < 0) {
      is_exact = is_exact && nexus_int128_negate(fractions[index].size, &fractions[index].size);
    }

    is_exact = is_exact && nexus_int128_to_int64(share, &out_shares[index]);
    NEXUS_PROGRAM_INVARIANT_ALWAYS(is_exact, "faustus: a share left 128 bits");

    fractions[index].id    = parts[index].id;
    fractions[index].place = index;
    left -= out_shares[index];
  }

  /* Fewer units are left than there are parts. */
  for (; left != 0; left -= unit) {
    FaustusFraction *next = &fractions[0];

    for (index = 1u; index < part_count; index++) {
      if (f_money_fraction_precedes(&fractions[index], next)) {
        next = &fractions[index];
      }
    }

    out_shares[next->place] += unit;
    /* Below every fraction: it has had its unit. */
    next->size = nexus_int128_from_int64(-1);
  }

  nexus_data_arena_release(&arena);

  return FF_NONE;
}
