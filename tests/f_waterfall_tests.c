/*
The waterfall: how a period's money is split to the cent, what each bucket asks
and gets, and the moves a confirmed division still needs.
*/
#include <nexus.h>

#include <faustus.h>

#define F_CHECK(condition) NEXUS_PROGRAM_ASSERT_ALWAYS((condition), "check failed: " #condition)

/* Small numbers as IDs: the order of the number is the order of the ID. */
static NexusUUID f_id(uint64 number) {
  NexusUUID id = nexus_identity_uuid_nil();

  id.lo = number;

  return id;
}

static FaustusPart f_part(uint64 number, uint64 weight) {
  FaustusPart part;

  part.id     = f_id(number);
  part.weight = weight;

  return part;
}

static void f_apportion_test(void) {
  FaustusPart   parts[3];
  FaustusAmount shares[3];

  parts[0] = f_part(3u, 1u);
  parts[1] = f_part(1u, 1u);
  parts[2] = f_part(2u, 1u);

  /* 100 in three: 33.33 each, and the cent left over goes to the smallest ID. */
  F_CHECK(faustus_money_apportion(100, parts, 3u, shares) == FF_NONE);
  F_CHECK(shares[0] == 33 && shares[1] == 34 && shares[2] == 33);

  /* The largest fraction goes first, whatever its ID: 0.2, 0.5 and 0.3 of a cent over 1, 5 and 3. */
  parts[0] = f_part(1u, 2u);
  parts[1] = f_part(3u, 5u);
  parts[2] = f_part(2u, 3u);
  F_CHECK(faustus_money_apportion(11, parts, 3u, shares) == FF_NONE);
  F_CHECK(shares[0] == 2 && shares[1] == 6 && shares[2] == 3);

  /* What goes back is split the same way, below zero. */
  F_CHECK(faustus_money_apportion(-11, parts, 3u, shares) == FF_NONE);
  F_CHECK(shares[0] == -2 && shares[1] == -6 && shares[2] == -3);

  /* A weight of nothing gets nothing, and the largest amounts and weights do not overflow. */
  parts[0] = f_part(1u, UINT64_MAX_VAL);
  parts[1] = f_part(2u, UINT64_MAX_VAL);
  parts[2] = f_part(3u, 0u);
  F_CHECK(faustus_money_apportion(INT64_MAX_VAL, parts, 3u, shares) == FF_NONE);
  F_CHECK(shares[0] == (INT64_MAX_VAL / 2) + 1 && shares[1] == INT64_MAX_VAL / 2 && shares[2] == 0);
  F_CHECK(faustus_money_apportion(INT64_MIN_VAL, parts, 3u, shares) == FF_NONE);
  F_CHECK(shares[0] == INT64_MIN_VAL / 2 && shares[1] == INT64_MIN_VAL / 2);
}

int main(void) {
  f_apportion_test();

  return 0;
}
