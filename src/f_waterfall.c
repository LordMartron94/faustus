/*
The waterfall: what each bucket asks of a period's money and what it gets. The
minimums are reserved first; then each layer takes, by priority, from what the
layers above left. Nothing here depends on the order the rules are listed in.
*/
#include <nexus.h>

#include <faustus.h>

#include "./f_internal.h"

#define FAUSTUS_WHOLE_POINTS 10000u /* 100 percent in hundredths of one */

/* A bucket where the waterfall reaches it. */
typedef struct FaustusSlot {
  NexusUUID layer;
  NexusUUID bucket;
  uint32    rank;
  uint32    priority;
  uint32    index;
} FaustusSlot;

/* The layer above first, then the higher priority, then the smaller ID. */
static int32 f_waterfall_slot_compare(const void *left, const void *right, void *user_data) {
  const FaustusSlot *first  = (const FaustusSlot *)left;
  const FaustusSlot *second = (const FaustusSlot *)right;

  (void)user_data;

  if (first->rank != second->rank) {
    return first->rank < second->rank ? -1 : 1;
  }

  if (!nexus_uint128_compare(first->layer, second->layer)) {
    return f_id_precedes(first->layer, second->layer) ? -1 : 1;
  }

  if (first->priority != second->priority) {
    return first->priority > second->priority ? -1 : 1;
  }

  if (nexus_uint128_compare(first->bucket, second->bucket)) {
    return 0;
  }

  return f_id_precedes(first->bucket, second->bucket) ? -1 : 1;
}

static const FaustusLayer *f_waterfall_layer_find(const FaustusRules *rules, NexusUUID id) {
  uint32 index;

  for (index = 0u; index < rules->layer_count; index++) {
    if (nexus_uint128_compare(rules->layers[index].id, id)) {
      return &rules->layers[index];
    }
  }

  return NULL;
}

/* TRUE when the percentages of the bucket's layer, up to this bucket, are more than the whole. */
static boolean f_waterfall_percentage_is_over(const FaustusRules *rules, uint32 at) {
  uint64 points = 0u;
  uint32 index;

  for (index = 0u; index <= at; index++) {
    if (rules->buckets[index].kind == FBK_PERCENT && nexus_uint128_compare(rules->buckets[index].layer, rules->buckets[at].layer)) {
      points += rules->buckets[index].points;
    }
  }

  return points > FAUSTUS_WHOLE_POINTS;
}

/* What of the rules fits without the chart, and the bucket at fault. */
static FaustusFault f_waterfall_rules_fit(const FaustusRules *rules, uint32 *out_index) {
  uint32 index;

  for (index = 0u; index < rules->bucket_count; index++) {
    const FaustusBucket *bucket = &rules->buckets[index];
    FaustusFault         fault  = FF_NONE;

    if (f_waterfall_layer_find(rules, bucket->layer) == NULL) {
      fault = FF_RULE_REFERENCE;
    } else if (bucket->amount < 0 || bucket->minimum < 0) {
      fault = FF_RULE_AMOUNT;
    } else if (bucket->kind == FBK_PERCENT && f_waterfall_percentage_is_over(rules, index)) {
      fault = FF_PERCENTAGE_OVER;
    }

    if (fault != FF_NONE) {
      if (out_index != NULL) {
        *out_index = index;
      }

      return fault;
    }
  }

  return FF_NONE;
}

static const FaustusVirtualAccount *f_waterfall_virtual_find(const FaustusChart *chart, NexusUUID id) {
  uint32 index;

  for (index = 0u; index < chart->virtual_account_count; index++) {
    if (nexus_uint128_compare(chart->virtual_accounts[index].id, id)) {
      return &chart->virtual_accounts[index];
    }
  }

  return NULL;
}

static boolean f_waterfall_target_is_set(const FaustusRules *rules, const FaustusBucket *bucket) {
  uint32 index;

  for (index = 0u; index < rules->target_count; index++) {
    const FaustusTarget *target = &rules->targets[index];

    if (nexus_uint128_compare(target->virtual_account, bucket->virtual_account) && (bucket->kind != FBK_BY_DATE || target->by != FAUSTUS_DAY_NONE)) {
      return TRUE;
    }
  }

  return FALSE;
}

/* What a bucket asks, its minimum aside: `entering` is what its layer has. */
static FaustusAmount f_waterfall_ask(const FaustusBucket *bucket, FaustusAmount entering, FaustusAmount income) {
  FaustusAmount base     = bucket->of_income ? income : entering;
  NexusInt128   scaled   = nexus_int128_from_int64(0);
  NexusInt128   quotient = nexus_int128_from_int64(0);
  int64         asked    = 0;
  boolean       is_exact;

  switch (bucket->kind) {
  case FBK_FIXED:
    return bucket->amount;
  case FBK_REMAINDER:
    return 0;
  case FBK_PERCENT:
    /* At most the whole of a 64-bit base, rounded down. */
    is_exact = nexus_int128_multiply(nexus_int128_from_int64(base), nexus_int128_from_uint64(bucket->points), &scaled) &&
               nexus_int128_divide(scaled, nexus_int128_from_uint64(FAUSTUS_WHOLE_POINTS), &quotient) && nexus_int128_to_int64(quotient, &asked);
    NEXUS_PROGRAM_INVARIANT_ALWAYS(is_exact, "faustus: a percentage left 64 bits");

    return asked;
  case FBK_FILL:
  case FBK_BY_DATE:
  case FBK_BILLS:
  case FBK_COUNT:
  default:
    NEXUS_PROGRAM_PANIC("faustus: the waterfall does not divide by this kind of bucket yet");

    return 0;
  }
}

/*
Gives the buckets of the slots what they still want, or, when the pool is less,
shares it in proportion to what they want. `parts` and `shares` have room for them.
*/
static void f_waterfall_give(const FaustusRules *rules, const FaustusSlot *slots, uint32 count, const FaustusAmount *wanted, FaustusAmount *pool,
                             FaustusPart *parts, FaustusAmount *shares, FaustusBucketShare *out_shares) {
  uint64  total    = 0u;
  boolean is_short = FALSE;
  uint32  index;

  for (index = 0u; index < count; index++) {
    FaustusAmount want = wanted[slots[index].index];

    parts[index].id     = rules->buckets[slots[index].index].id;
    parts[index].weight = (uint64)want;

    /* Only up to the pool, so that the sum fits. */
    if (!is_short && (uint64)want > (uint64)*pool - total) {
      is_short = TRUE;
    } else if (!is_short) {
      total += (uint64)want;
    }
  }

  if (is_short) {
    (void)faustus_money_apportion(*pool, parts, count, shares);
  }

  for (index = 0u; index < count; index++) {
    out_shares[slots[index].index].given += is_short ? shares[index] : wanted[slots[index].index];
  }

  *pool = is_short ? 0 : *pool - (FaustusAmount)total;
}

/* How many slots from `at` on are of its layer and, when asked, its priority. */
static uint32 f_waterfall_group_get(const FaustusSlot *slots, uint32 count, uint32 at, boolean is_by_priority) {
  uint32 end;

  for (end = at + 1u; end < count; end++) {
    if (!nexus_uint128_compare(slots[end].layer, slots[at].layer) || (is_by_priority && slots[end].priority != slots[at].priority)) {
      break;
    }
  }

  return end - at;
}

/* One layer: its priorities, the higher first, then its remainder buckets. */
static void f_waterfall_layer_divide(const FaustusRules *rules, const FaustusSlot *slots, uint32 count, FaustusAmount income, FaustusAmount *pool,
                                     FaustusAmount *wanted, FaustusPart *parts, FaustusAmount *shares, FaustusBucketShare *out_shares) {
  FaustusAmount entering = *pool;
  uint64        weights  = 0u;
  uint32        rest     = 0u;
  uint32        at;
  uint32        size;

  /* What was reserved for this layer enters it too. */
  for (at = 0u; at < count; at++) {
    entering += out_shares[slots[at].index].given;
  }

  for (at = 0u; at < count; at++) {
    const FaustusBucket *bucket = &rules->buckets[slots[at].index];
    FaustusAmount        asked  = f_waterfall_ask(bucket, entering, income);
    FaustusAmount        given  = out_shares[slots[at].index].given;

    out_shares[slots[at].index].asked = asked > bucket->minimum ? asked : bucket->minimum;
    wanted[slots[at].index] =
        bucket->kind != FBK_REMAINDER && out_shares[slots[at].index].asked > given ? out_shares[slots[at].index].asked - given : 0;
  }

  for (at = 0u; at < count; at += size) {
    size = f_waterfall_group_get(slots, count, at, TRUE);
    f_waterfall_give(rules, slots + at, size, wanted, pool, parts, shares, out_shares);
  }

  for (at = 0u; at < count; at++) {
    const FaustusBucket *bucket = &rules->buckets[slots[at].index];

    if (bucket->kind == FBK_REMAINDER) {
      parts[rest].id     = bucket->id;
      parts[rest].weight = bucket->weight == 0u ? 1u : bucket->weight;
      weights += parts[rest].weight;
      rest++;
    }
  }

  if (weights == 0u) {
    return;
  }

  (void)faustus_money_apportion(*pool, parts, rest, shares);
  *pool = 0;
  rest  = 0u;

  for (at = 0u; at < count; at++) {
    FaustusBucketShare *share = &out_shares[slots[at].index];

    if (rules->buckets[slots[at].index].kind == FBK_REMAINDER) {
      share->given += shares[rest];
      share->asked = share->given > share->asked ? share->given : share->asked;
      rest++;
    }
  }
}

FaustusFault faustus_waterfall_rules_check(const FaustusRules *rules, const FaustusChart *chart, uint32 *out_index) {
  FaustusFault fault = f_waterfall_rules_fit(rules, out_index);
  uint32       index;

  for (index = 0u; fault == FF_NONE && index < rules->bucket_count; index++) {
    const FaustusBucket         *bucket          = &rules->buckets[index];
    const FaustusVirtualAccount *virtual_account = f_waterfall_virtual_find(chart, bucket->virtual_account);
    boolean                      needs_target    = bucket->kind == FBK_FILL || bucket->kind == FBK_BY_DATE;

    if (nexus_uint128_compare(bucket->virtual_account, faustus_ledger_unassigned_id())) {
      fault = FF_SAME_PLACE;
    } else if (virtual_account == NULL) {
      fault = FF_VIRTUAL_ACCOUNT_UNKNOWN;
    } else if (virtual_account->closed) {
      fault = FF_ACCOUNT_CLOSED;
    } else if (needs_target && !f_waterfall_target_is_set(rules, bucket)) {
      fault = FF_TARGET_MISSING;
    }

    if (fault != FF_NONE && out_index != NULL) {
      *out_index = index;
    }
  }

  return fault;
}

FaustusFault faustus_waterfall_divide(const FaustusRules *rules, const FaustusPeriodFigures *figures, FaustusBucketShare *out_shares) {
  FaustusFault  fault  = f_waterfall_rules_fit(rules, NULL);
  uint_large    room   = (uint_large)rules->bucket_count + 1u;
  FaustusAmount income = figures->income > 0 ? figures->income : 0;
  FaustusAmount pool;

  NexusDataArena arena;
  NexusDataArray order;

  FaustusSlot   *slots;
  FaustusAmount *wanted;
  FaustusAmount *shares;
  FaustusPart   *parts;

  uint32 index;
  uint32 at;
  uint32 size;

  if (fault != FF_NONE) {
    return fault;
  }

  if ((figures->returned > 0 && figures->income > INT64_MAX_VAL - figures->returned) ||
      (figures->returned < 0 && figures->income < INT64_MIN_VAL - figures->returned)) {
    return FF_OVERFLOW;
  }

  pool = figures->income + figures->returned;
  pool = pool > 0 ? pool : 0;

  nexus_data_arena_initialize(&arena);
  slots  = (FaustusSlot *)nexus_data_arena_allocate(&arena, room * NEXUS_SIZEOF(*slots));
  wanted = (FaustusAmount *)nexus_data_arena_allocate(&arena, room * NEXUS_SIZEOF(*wanted));
  shares = (FaustusAmount *)nexus_data_arena_allocate(&arena, room * NEXUS_SIZEOF(*shares));
  parts  = (FaustusPart *)nexus_data_arena_allocate(&arena, room * NEXUS_SIZEOF(*parts));

  for (index = 0u; index < rules->bucket_count; index++) {
    const FaustusBucket *bucket = &rules->buckets[index];

    slots[index].layer    = bucket->layer;
    slots[index].bucket   = bucket->id;
    slots[index].rank     = f_waterfall_layer_find(rules, bucket->layer)->rank;
    slots[index].priority = bucket->priority;
    slots[index].index    = index;

    out_shares[index].bucket          = bucket->id;
    out_shares[index].virtual_account = bucket->virtual_account;
    out_shares[index].asked           = 0;
    out_shares[index].given           = 0;
    out_shares[index].flags           = 0u;
    wanted[index]                     = bucket->minimum;
  }

  if (rules->bucket_count > 1u) {
    order = nexus_data_array_view_create(slots, NEXUS_SIZEOF(*slots), rules->bucket_count);
    nexus_data_array_sort(&order, f_waterfall_slot_compare, NULL);
  }

  /* The minimums, in the order the waterfall fills. */
  for (at = 0u; at < rules->bucket_count; at += size) {
    size = f_waterfall_group_get(slots, rules->bucket_count, at, TRUE);
    f_waterfall_give(rules, slots + at, size, wanted, &pool, parts, shares, out_shares);
  }

  for (at = 0u; at < rules->bucket_count; at += size) {
    size = f_waterfall_group_get(slots, rules->bucket_count, at, FALSE);
    f_waterfall_layer_divide(rules, slots + at, size, income, &pool, wanted, parts, shares, out_shares);
  }

  nexus_data_arena_release(&arena);

  return FF_NONE;
}

/* What one virtual account should have from the division, less what it has. */
typedef struct FaustusGap {
  NexusUUID   virtual_account;
  NexusInt128 amount;
} FaustusGap;

static int32 f_waterfall_gap_compare(const void *left, const void *right, void *user_data) {
  const FaustusGap *first  = (const FaustusGap *)left;
  const FaustusGap *second = (const FaustusGap *)right;

  (void)user_data;

  if (nexus_uint128_compare(first->virtual_account, second->virtual_account)) {
    return 0;
  }

  return f_id_precedes(first->virtual_account, second->virtual_account) ? -1 : 1;
}

static void f_waterfall_gap_add(NexusDataList *gaps, NexusUUID virtual_account, FaustusAmount amount) {
  FaustusGap  made;
  FaustusGap *gap = NULL;
  uint_large  index;
  boolean     is_exact;

  for (index = 0u; gap == NULL && index < nexus_data_list_length_get(gaps); index++) {
    FaustusGap *each = (FaustusGap *)nexus_data_list_at(gaps, index);

    if (nexus_uint128_compare(each->virtual_account, virtual_account)) {
      gap = each;
    }
  }

  if (gap == NULL) {
    made.virtual_account = virtual_account;
    made.amount          = nexus_int128_from_int64(0);
    gap                  = (FaustusGap *)nexus_data_list_append(gaps, &made);
  }

  /* Fewer than 2^32 amounts of 64 bits fit 128. */
  is_exact = nexus_int128_add(gap->amount, nexus_int128_from_int64(amount), &gap->amount);
  NEXUS_PROGRAM_INVARIANT_ALWAYS(is_exact, "faustus: a difference left 128 bits");
}

FaustusFault faustus_waterfall_difference(const FaustusPeriodFigures *figures, const FaustusBucketShare *shares, uint32 share_count,
                                          FaustusMove *out_moves, uint32 capacity, uint32 *out_count) {
  NexusUUID      unassigned = faustus_ledger_unassigned_id();
  NexusDataArena arena;
  NexusDataList *gaps;
  FaustusFault   fault = FF_NONE;
  uint32         count = 0u;
  uint_large     index;

  nexus_data_arena_initialize(&arena);
  gaps = nexus_data_list_create_in_arena(&arena, NEXUS_SIZEOF(FaustusGap), (uint_large)share_count + figures->account_count + 1u);

  for (index = 0u; index < share_count; index++) {
    f_waterfall_gap_add(gaps, shares[index].virtual_account, shares[index].given);
  }

  for (index = 0u; index < figures->account_count; index++) {
    FaustusAmount divided = figures->accounts[index].divided;

    if (divided == INT64_MIN_VAL) {
      fault = FF_OVERFLOW;
    } else {
      f_waterfall_gap_add(gaps, figures->accounts[index].virtual_account, -divided);
    }
  }

  if (nexus_data_list_length_get(gaps) > 1u) {
    NexusDataArray order = nexus_data_array_view_create(nexus_data_list_at(gaps, 0u), NEXUS_SIZEOF(FaustusGap), nexus_data_list_length_get(gaps));

    nexus_data_array_sort(&order, f_waterfall_gap_compare, NULL);
  }

  for (index = 0u; fault == FF_NONE && index < nexus_data_list_length_get(gaps); index++) {
    const FaustusGap *gap    = (const FaustusGap *)nexus_data_list_at_const(gaps, index);
    int64             amount = 0;

    if (!nexus_int128_to_int64(gap->amount, &amount) || amount == INT64_MIN_VAL) {
      fault = FF_OVERFLOW;
    } else if (amount != 0) {
      if (count < capacity) {
        out_moves[count].from   = amount > 0 ? unassigned : gap->virtual_account;
        out_moves[count].to     = amount > 0 ? gap->virtual_account : unassigned;
        out_moves[count].amount = amount > 0 ? amount : -amount;
      }

      count++;
    }
  }

  nexus_data_arena_release(&arena);

  if (fault != FF_NONE) {
    return fault;
  }

  *out_count = count;

  return count > capacity ? FF_CAPACITY : FF_NONE;
}
