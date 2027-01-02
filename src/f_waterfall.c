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
    return nexus_identity_uuid_precedes(first->layer, second->layer) ? -1 : 1;
  }

  if (first->priority != second->priority) {
    return first->priority > second->priority ? -1 : 1;
  }

  if (nexus_uint128_compare(first->bucket, second->bucket)) {
    return 0;
  }

  return nexus_identity_uuid_precedes(first->bucket, second->bucket) ? -1 : 1;
}

const FaustusLayer *f_waterfall_layer_find(const FaustusRules *rules, NexusUUID id) {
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

/* Whether a cover-the-bills bucket's limit is none of: absent, an amount at least its minimum, or a share without one. */
static boolean f_waterfall_limit_is_wrong(const FaustusBucket *bucket) {
  boolean is_twice       = bucket->amount > 0 && bucket->points > 0u;
  boolean is_over        = bucket->points > FAUSTUS_WHOLE_POINTS;
  boolean is_under_least = bucket->amount > 0 && bucket->minimum > bucket->amount;
  /* A minimum is reserved before the layer's money is known, so no share can hold it. */
  boolean is_share_with_least = bucket->points > 0u && bucket->minimum > 0;

  return is_twice || is_over || is_under_least || is_share_with_least;
}

/* What of the rules fits without the chart, and the bucket at fault. */
static FaustusFault f_waterfall_rules_fit(const FaustusRules *rules, uint32 *out_index) {
  uint32 index;

  for (index = 0u; index < rules->bucket_count; index++) {
    const FaustusBucket *bucket = &rules->buckets[index];
    FaustusFault         fault  = FF_NONE;

    if (f_waterfall_layer_find(rules, bucket->layer) == NULL) {
      fault = FF_RULE_REFERENCE;
    } else if (bucket->amount < 0 || bucket->minimum < 0 || (bucket->kind == FBK_BILLS && f_waterfall_limit_is_wrong(bucket))) {
      fault = FF_RULE_AMOUNT;
    } else if (bucket->kind == FBK_PERCENT && f_waterfall_percentage_is_over(rules, index)) {
      fault = FF_PERCENTAGE_OVER;
    } else if ((bucket->own_period.every > 0u && (bucket->kind != FBK_FIXED || bucket->own_period.unit >= FRU_COUNT || rules->period_count == 0u)) ||
               (bucket->kind == FBK_BY_DATE && rules->period_count == 0u)) {
      fault = FF_RHYTHM_INVALID;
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

const FaustusTarget *f_waterfall_target_find(const FaustusRules *rules, NexusUUID virtual_account) {
  uint32 index;

  for (index = 0u; index < rules->target_count; index++) {
    if (nexus_uint128_compare(rules->targets[index].virtual_account, virtual_account)) {
      return &rules->targets[index];
    }
  }

  return NULL;
}

static boolean f_waterfall_target_is_set(const FaustusRules *rules, const FaustusBucket *bucket) {
  const FaustusTarget *target = f_waterfall_target_find(rules, bucket->virtual_account);

  return target != NULL && (bucket->kind != FBK_BY_DATE || target->by != FAUSTUS_DAY_NONE);
}

/* A 128-bit sum of amounts held to what 64 bits say. */
static FaustusAmount f_waterfall_clamp(NexusInt128 amount) {
  int64 held = 0;

  if (nexus_int128_to_int64(amount, &held)) {
    return held;
  }

  return nexus_int128_compare(amount, nexus_int128_from_int64(0)) < 0 ? INT64_MIN_VAL : INT64_MAX_VAL;
}

static NexusInt128 f_waterfall_plus(NexusInt128 sum, FaustusAmount amount) {
  boolean is_exact = nexus_int128_add(sum, nexus_int128_from_int64(amount), &sum);

  NEXUS_PROGRAM_INVARIANT(is_exact, "faustus: a sum of amounts left 128 bits");

  return sum;
}

/* The amount over `periods`, rounded up so that they hold all of it. */
static FaustusAmount f_waterfall_spread(FaustusAmount amount, uint32 periods) {
  FaustusAmount over = periods == 0u ? 1 : (FaustusAmount)periods;

  return (amount / over) + (amount % over > 0 ? 1 : 0);
}

/* What a fixed bucket's amount for its own period comes to in this budget period. */
static FaustusAmount f_waterfall_own_amount(const FaustusRules *rules, FaustusPeriod period, const FaustusBucket *bucket, FaustusAmount amount) {
  const FaustusRhythm *own = &bucket->own_period;
  const FaustusRhythm *budget;
  NexusInt128          share = nexus_int128_from_int64(0);
  NexusInt128          length;
  NexusInt128          quotient = nexus_int128_from_int64(0);
  boolean              is_exact;
  uint32               starts;

  if (own->every == 0u) {
    return amount;
  }

  budget = &rules->periods[rules->period_count - 1u].rhythm;

  if (!f_period_is_longer(own, budget)) {
    starts = faustus_period_starts(own, period);

    if (starts != 0u && amount > INT64_MAX_VAL / (FaustusAmount)starts) {
      return INT64_MAX_VAL;
    }

    return amount * (FaustusAmount)starts;
  }

  if (period.last < own->start) {
    return 0;
  }

  /* amount times the budget's length over the own one, rounded up. */
  length   = nexus_int128_from_int64((int64)own->every * f_period_units_a_year(budget->unit));
  is_exact = nexus_int128_multiply(nexus_int128_from_int64(amount), nexus_int128_from_int64((int64)budget->every * f_period_units_a_year(own->unit)),
                                   &share) &&
             nexus_int128_add(share, nexus_int128_from_int64(((int64)own->every * f_period_units_a_year(budget->unit)) - 1), &share) &&
             nexus_int128_divide(share, length, &quotient);
  NEXUS_PROGRAM_INVARIANT(is_exact, "faustus: a share of 64 bits left 128");

  return f_waterfall_clamp(quotient);
}

/* The bucket's points of what entered its layer or of the income: at most the whole of a 64-bit base, rounded down. */
static FaustusAmount f_waterfall_share_of(const FaustusBucket *bucket, FaustusAmount entering, FaustusAmount income) {
  FaustusAmount base     = bucket->of_income ? income : entering;
  NexusInt128   scaled   = nexus_int128_from_int64(0);
  NexusInt128   quotient = nexus_int128_from_int64(0);
  int64         share    = 0;
  boolean       is_exact;

  is_exact = nexus_int128_multiply(nexus_int128_from_int64(base), nexus_int128_from_uint64(bucket->points), &scaled) &&
             nexus_int128_divide(scaled, nexus_int128_from_uint64(FAUSTUS_WHOLE_POINTS), &quotient) && nexus_int128_to_int64(quotient, &share);
  NEXUS_PROGRAM_INVARIANT(is_exact, "faustus: a percentage left 64 bits");

  return share;
}

/* What the limit of a cover-the-bills bucket comes to; FAUSTUS_UNCAPPED without one and for the other kinds. */
static FaustusAmount f_waterfall_limit(const FaustusBucket *bucket, FaustusAmount entering, FaustusAmount income) {
  if (bucket->kind != FBK_BILLS || (bucket->amount == 0 && bucket->points == 0u)) {
    return FAUSTUS_UNCAPPED;
  }

  return bucket->points > 0u ? f_waterfall_share_of(bucket, entering, income) : bucket->amount;
}

/* What a bucket asks, its minimum aside: `entering` is what its layer has. */
static FaustusAmount f_waterfall_ask(const FaustusRules *rules, FaustusPeriod period, const FaustusBucket *bucket, FaustusAmount entering,
                                     FaustusAmount income) {
  switch (bucket->kind) {
  case FBK_FIXED:
    return f_waterfall_own_amount(rules, period, bucket, bucket->amount);
  case FBK_REMAINDER:
    return 0;
  case FBK_PERCENT:
    return f_waterfall_share_of(bucket, entering, income);
  case FBK_FILL:
  case FBK_BY_DATE:
  case FBK_BILLS:
  case FBK_COUNT:
  default:
    /* Those that fill to a need are asked by it, not here. */
    NEXUS_PROGRAM_PANIC("faustus: not a kind of bucket");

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

/*
What the other buckets of its account leave a bucket of its need: what was given
them, and in its own priority what those before it ask.
*/
static FaustusAmount f_waterfall_left_of_need(const FaustusBucketShare *out_shares, const FaustusSlot *slots, uint32 at, const FaustusAmount *need,
                                              uint32 bucket_count) {
  uint32        own  = slots[at].index;
  NexusInt128   left = nexus_int128_from_int64(need[own]);
  boolean       is_before;
  uint32        index;
  uint32        other;
  FaustusAmount result;

  for (index = 0u; index < bucket_count; index++) {
    if (index == own || !nexus_uint128_compare(out_shares[index].virtual_account, out_shares[own].virtual_account)) {
      continue;
    }

    is_before = FALSE;

    for (other = 0u; other < at; other++) {
      is_before = is_before || (slots[other].index == index && slots[other].priority == slots[at].priority);
    }

    left = f_waterfall_plus(left, is_before ? -out_shares[index].asked : -out_shares[index].given);
  }

  result = f_waterfall_clamp(left);

  return result > 0 ? result : 0;
}

/* One layer: its priorities, the higher first, then its remainder buckets. */
static void f_waterfall_layer_divide(const FaustusRules *rules, FaustusPeriod period, const FaustusSlot *slots, uint32 count, FaustusAmount income,
                                     FaustusAmount *pool, const FaustusAmount *need, FaustusAmount *wanted, FaustusPart *parts, FaustusAmount *shares,
                                     FaustusBucketShare *out_shares) {
  FaustusAmount entering = *pool;
  uint64        weights  = 0u;
  uint32        rest     = 0u;
  uint32        at;
  uint32        member;
  uint32        size;

  /* What was reserved for this layer enters it too. */
  for (at = 0u; at < count; at++) {
    entering += out_shares[slots[at].index].given;
  }

  /* A percentage limit is known only once the layer's money is. */
  for (at = 0u; at < count; at++) {
    out_shares[slots[at].index].limit = f_waterfall_limit(&rules->buckets[slots[at].index], entering, income);
  }

  for (at = 0u; at < count; at += size) {
    size = f_waterfall_group_get(slots, count, at, TRUE);

    for (member = at; member < at + size; member++) {
      const FaustusBucket *bucket = &rules->buckets[slots[member].index];
      FaustusAmount        given  = out_shares[slots[member].index].given;
      FaustusAmount        asked;
      FaustusAmount        minimum;

      if (need[slots[member].index] == FAUSTUS_UNCAPPED) {
        asked   = f_waterfall_ask(rules, period, bucket, entering, income);
        minimum = f_waterfall_own_amount(rules, period, bucket, bucket->minimum);
        asked   = asked > minimum ? asked : minimum;
      } else {
        asked = f_waterfall_left_of_need(out_shares, slots, member, need, rules->bucket_count);

        if (bucket->kind == FBK_BILLS) {
          FaustusAmount limit = out_shares[slots[member].index].limit;

          asked = limit != FAUSTUS_UNCAPPED && asked > limit ? limit : asked;
        }
      }

      asked                                 = asked > given ? asked : given;
      out_shares[slots[member].index].asked = asked;
      wanted[slots[member].index]           = bucket->kind != FBK_REMAINDER ? asked - given : 0;
    }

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
    const FaustusVirtualAccount *virtual_account = f_ledger_virtual_find(chart, bucket->virtual_account);
    boolean                      needs_target    = bucket->kind == FBK_FILL || bucket->kind == FBK_BY_DATE;

    if (nexus_uint128_compare(bucket->virtual_account, faustus_ledger_unassigned_id()) ||
        nexus_uint128_compare(bucket->virtual_account, faustus_ledger_due_later_id())) {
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

  for (index = 0u; fault == FF_NONE && index < rules->target_count; index++) {
    if (rules->targets[index].amount <= 0) {
      fault = FF_RULE_AMOUNT;
    }
  }

  for (index = 0u; fault == FF_NONE && index < rules->leftover_count; index++) {
    const FaustusLeftoverRule   *leftover = &rules->leftovers[index];
    const FaustusVirtualAccount *receiver = f_ledger_virtual_find(chart, leftover->to);

    if (leftover->rule != FL_MOVE) {
      continue;
    }

    if (nexus_uint128_compare(leftover->to, leftover->virtual_account) || nexus_uint128_compare(leftover->to, faustus_ledger_unassigned_id()) ||
        nexus_uint128_compare(leftover->to, faustus_ledger_due_later_id())) {
      fault = FF_SAME_PLACE;
    } else if (receiver == NULL) {
      fault = FF_VIRTUAL_ACCOUNT_UNKNOWN;
    } else if (receiver->closed) {
      fault = FF_ACCOUNT_CLOSED;
    } else if (faustus_waterfall_leftover(rules, leftover->to, NULL) != FL_KEEP) {
      fault = FF_LEFTOVER_CHAIN;
    }
  }

  return fault;
}

FaustusLeftover faustus_waterfall_leftover(const FaustusRules *rules, NexusUUID virtual_account, NexusUUID *out_to) {
  boolean is_fed      = FALSE;
  boolean is_covering = FALSE;
  uint32  index;

  if (out_to != NULL) {
    *out_to = nexus_identity_uuid_nil();
  }

  for (index = 0u; index < rules->leftover_count; index++) {
    const FaustusLeftoverRule *leftover = &rules->leftovers[index];

    if (leftover->rule == FL_DEFAULT || !nexus_uint128_compare(leftover->virtual_account, virtual_account)) {
      continue;
    }

    if (out_to != NULL && leftover->rule == FL_MOVE) {
      *out_to = leftover->to;
    }

    return leftover->rule;
  }

  for (index = 0u; index < rules->bucket_count; index++) {
    if (nexus_uint128_compare(rules->buckets[index].virtual_account, virtual_account)) {
      is_fed      = TRUE;
      is_covering = is_covering || rules->buckets[index].kind == FBK_BILLS;
    }
  }

  return is_fed && !is_covering && f_waterfall_target_find(rules, virtual_account) == NULL ? FL_RETURN : FL_KEEP;
}

static int32 f_waterfall_figure_compare(const void *left, const void *right, void *user_data) {
  const FaustusFigure *first  = *(const FaustusFigure *const *)left;
  const FaustusFigure *second = *(const FaustusFigure *const *)right;

  (void)user_data;

  if (nexus_uint128_compare(first->virtual_account, second->virtual_account)) {
    return 0;
  }

  return nexus_identity_uuid_precedes(first->virtual_account, second->virtual_account) ? -1 : 1;
}

FaustusFault faustus_waterfall_leftovers(const FaustusRules *rules, const FaustusPeriodFigures *figures, FaustusMove *out_moves, uint32 capacity,
                                         uint32 *out_count) {
  NexusUUID             unassigned = faustus_ledger_unassigned_id();
  const FaustusFigure **order;
  NexusDataArena        arena;
  NexusDataArray        view;
  FaustusFault          fault = FF_NONE;
  uint32                count = 0u;
  uint32                index;

  nexus_data_arena_initialize(&arena);
  order = (const FaustusFigure **)nexus_data_arena_allocate(&arena, ((uint_large)figures->account_count + 1u) * NEXUS_SIZEOF(*order));

  for (index = 0u; index < figures->account_count; index++) {
    order[index] = &figures->accounts[index];
  }

  if (figures->account_count > 1u) {
    view = nexus_data_array_view_create((void *)order, NEXUS_SIZEOF(*order), figures->account_count);
    nexus_data_array_sort(&view, f_waterfall_figure_compare, NULL);
  }

  for (index = 0u; fault == FF_NONE && index < figures->account_count; index++) {
    const FaustusFigure *account = order[index];
    NexusUUID            moved_to;
    FaustusLeftover      rule = faustus_waterfall_leftover(rules, account->virtual_account, &moved_to);
    FaustusAmount        gap;

    if (rule == FL_KEEP) {
      continue;
    }

    gap = f_waterfall_clamp(f_waterfall_plus(nexus_int128_from_int64(account->unspent), account->carried));

    if (gap == INT64_MIN_VAL) {
      fault = FF_OVERFLOW;
    } else if (gap != 0) {
      if (count < capacity) {
        NexusUUID receiver = rule == FL_MOVE ? moved_to : unassigned;

        out_moves[count].from   = gap > 0 ? account->virtual_account : receiver;
        out_moves[count].to     = gap > 0 ? receiver : account->virtual_account;
        out_moves[count].amount = gap > 0 ? gap : -gap;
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

/* What an account holds for a target or bills: without this period's spending, division and own moves, leftover moves made. */
static FaustusAmount f_waterfall_balance(const FaustusPeriodFigures *figures, NexusUUID virtual_account, const FaustusMove *pending, uint32 count) {
  NexusInt128 balance = nexus_int128_from_int64(0);
  uint32      index;

  for (index = 0u; index < figures->account_count; index++) {
    const FaustusFigure *account = &figures->accounts[index];

    if (nexus_uint128_compare(account->virtual_account, virtual_account)) {
      balance = f_waterfall_plus(balance, account->before_spending);
      balance = f_waterfall_plus(balance, -account->divided);
      balance = f_waterfall_plus(balance, -account->moved);
    }
  }

  for (index = 0u; index < count; index++) {
    if (nexus_uint128_compare(pending[index].from, virtual_account)) {
      balance = f_waterfall_plus(balance, -pending[index].amount);
    }

    if (nexus_uint128_compare(pending[index].to, virtual_account)) {
      balance = f_waterfall_plus(balance, pending[index].amount);
    }
  }

  return f_waterfall_clamp(balance);
}

static int32 f_waterfall_bill_compare(const void *left, const void *right, void *user_data) {
  const FaustusBill *first  = *(const FaustusBill *const *)left;
  const FaustusBill *second = *(const FaustusBill *const *)right;

  (void)user_data;

  if (first->due != second->due) {
    return first->due < second->due ? -1 : 1;
  }

  /* The one asked over fewer periods first; equal ones ask the same either way round. */
  if (first->periods != second->periods) {
    return first->periods < second->periods ? -1 : 1;
  }

  if (first->amount == second->amount) {
    return 0;
  }

  return first->amount < second->amount ? -1 : 1;
}

/* What the period's bills of an account ask: the money there goes to the earliest first. */
static FaustusAmount f_waterfall_bills_need(NexusDataArena *arena, const FaustusPeriodFigures *figures, NexusUUID virtual_account,
                                            FaustusAmount balance) {
  const FaustusBill **order = (const FaustusBill **)nexus_data_arena_allocate(arena, ((uint_large)figures->bill_count + 1u) * NEXUS_SIZEOF(*order));
  FaustusAmount       money = balance > 0 ? balance : 0;
  NexusInt128         need  = nexus_int128_from_int64(0);
  NexusDataArray      view;
  uint32              count = 0u;
  uint32              index;

  for (index = 0u; index < figures->bill_count; index++) {
    if (nexus_uint128_compare(figures->bills[index].virtual_account, virtual_account) && figures->bills[index].amount > 0) {
      order[count] = &figures->bills[index];
      count++;
    }
  }

  if (count > 1u) {
    view = nexus_data_array_view_create((void *)order, NEXUS_SIZEOF(*order), count);
    nexus_data_array_sort(&view, f_waterfall_bill_compare, NULL);
  }

  for (index = 0u; index < count; index++) {
    FaustusAmount covered = money < order[index]->amount ? money : order[index]->amount;

    money -= covered;
    need = f_waterfall_plus(need, f_waterfall_spread(order[index]->amount - covered, order[index]->periods));
  }

  return f_waterfall_clamp(need);
}

/*
What a bucket that fills to a need has to see given to its account this period;
FAUSTUS_UNCAPPED for the other kinds, which ask whatever their account holds. `short_of` is what its date lacks in all.
*/
static FaustusFault f_waterfall_need(NexusDataArena *arena, const FaustusRules *rules, const FaustusPeriodFigures *figures,
                                     const FaustusBucket *bucket, const FaustusMove *pending, uint32 pending_count, FaustusAmount *out_need,
                                     FaustusAmount *out_short_of) {
  const FaustusTarget *target;
  FaustusAmount        balance;
  FaustusAmount        missing;
  FaustusFault         fault;
  uint32               periods = 1u;

  *out_need     = FAUSTUS_UNCAPPED;
  *out_short_of = 0;

  if (bucket->kind != FBK_FILL && bucket->kind != FBK_BY_DATE && bucket->kind != FBK_BILLS) {
    return FF_NONE;
  }

  balance = f_waterfall_balance(figures, bucket->virtual_account, pending, pending_count);

  if (bucket->kind == FBK_BILLS) {
    *out_need = f_waterfall_bills_need(arena, figures, bucket->virtual_account, balance);

    return FF_NONE;
  }

  if (!f_waterfall_target_is_set(rules, bucket)) {
    return FF_TARGET_MISSING;
  }

  target  = f_waterfall_target_find(rules, bucket->virtual_account);
  missing = f_waterfall_clamp(f_waterfall_plus(nexus_int128_from_int64(target->amount), balance == INT64_MIN_VAL ? INT64_MAX_VAL : -balance));
  missing = missing > 0 ? missing : 0;

  if (bucket->kind == FBK_FILL) {
    *out_need = missing;

    return FF_NONE;
  }

  fault = faustus_period_until(rules->periods, rules->period_count, figures->period, target->by, &periods);

  *out_need     = f_waterfall_spread(missing, periods);
  *out_short_of = periods == 1u ? missing : 0;

  return fault;
}

FaustusFault faustus_waterfall_returned(const FaustusPeriodFigures *figures, const FaustusMove *moves, uint32 move_count,
                                        FaustusAmount *out_returned) {
  NexusUUID   unassigned = faustus_ledger_unassigned_id();
  NexusInt128 returned   = nexus_int128_from_int64(figures->returned);
  uint32      index;

  for (index = 0u; index < move_count; index++) {
    if (nexus_uint128_compare(moves[index].to, unassigned)) {
      returned = f_waterfall_plus(returned, moves[index].amount);
    } else if (nexus_uint128_compare(moves[index].from, unassigned)) {
      returned = f_waterfall_plus(returned, -moves[index].amount);
    }
  }

  return nexus_int128_to_int64(returned, out_returned) ? FF_NONE : FF_OVERFLOW;
}

/*
Tells of each cover-the-bills bucket what its account's bills ask and what of it stays uncovered over its limit. Both are
judged on the whole division, so neither goes by which of the account's buckets filled first.
*/
static void f_waterfall_over_tell(const FaustusRules *rules, const FaustusAmount *need, FaustusBucketShare *out_shares) {
  uint32 index;
  uint32 other;

  for (index = 0u; index < rules->bucket_count; index++) {
    FaustusBucketShare *share = &out_shares[index];
    NexusInt128         left;
    FaustusAmount       over;

    if (rules->buckets[index].kind != FBK_BILLS) {
      continue;
    }

    share->needed = need[index];

    if (share->limit == FAUSTUS_UNCAPPED) {
      continue;
    }

    left = f_waterfall_plus(nexus_int128_from_int64(need[index]), -share->limit);

    for (other = 0u; other < rules->bucket_count; other++) {
      if (other != index && nexus_uint128_compare(out_shares[other].virtual_account, share->virtual_account)) {
        left = f_waterfall_plus(left, -out_shares[other].given);
      }
    }

    over        = f_waterfall_clamp(left);
    share->over = over > 0 ? over : 0;
  }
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
  FaustusAmount *need;
  FaustusAmount *short_of;
  FaustusPart   *parts;
  FaustusMove   *pending;

  NexusInt128   money;
  FaustusAmount returned = 0;

  uint32 pending_count = 0u;

  uint32 index;
  uint32 at;
  uint32 size;

  if (fault != FF_NONE) {
    return fault;
  }

  nexus_data_arena_initialize(&arena);
  pending = (FaustusMove *)nexus_data_arena_allocate(&arena, ((uint_large)figures->account_count + 1u) * NEXUS_SIZEOF(*pending));
  fault   = faustus_waterfall_leftovers(rules, figures, pending, figures->account_count, &pending_count);

  /* What returns and is not recorded yet is there to divide. */
  if (fault == FF_NONE) {
    fault = faustus_waterfall_returned(figures, pending, pending_count, &returned);
  }

  money = f_waterfall_plus(nexus_int128_from_int64(figures->income), returned);

  if (fault == FF_NONE && !nexus_int128_to_int64(money, &pool)) {
    fault = FF_OVERFLOW;
  }

  if (fault != FF_NONE) {
    nexus_data_arena_release(&arena);

    return fault;
  }

  pool = pool > 0 ? pool : 0;

  slots    = (FaustusSlot *)nexus_data_arena_allocate(&arena, room * NEXUS_SIZEOF(*slots));
  wanted   = (FaustusAmount *)nexus_data_arena_allocate(&arena, room * NEXUS_SIZEOF(*wanted));
  shares   = (FaustusAmount *)nexus_data_arena_allocate(&arena, room * NEXUS_SIZEOF(*shares));
  need     = (FaustusAmount *)nexus_data_arena_allocate(&arena, room * NEXUS_SIZEOF(*need));
  short_of = (FaustusAmount *)nexus_data_arena_allocate(&arena, room * NEXUS_SIZEOF(*short_of));
  parts    = (FaustusPart *)nexus_data_arena_allocate(&arena, room * NEXUS_SIZEOF(*parts));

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
    out_shares[index].limit           = FAUSTUS_UNCAPPED;
    out_shares[index].needed          = 0;
    out_shares[index].over            = 0;
    out_shares[index].flags           = 0u;
  }

  for (index = 0u; fault == FF_NONE && index < rules->bucket_count; index++) {
    fault = f_waterfall_need(&arena, rules, figures, &rules->buckets[index], pending, pending_count, &need[index], &short_of[index]);
  }

  if (fault != FF_NONE) {
    nexus_data_arena_release(&arena);

    return fault;
  }

  if (rules->bucket_count > 1u) {
    order = nexus_data_array_view_create(slots, NEXUS_SIZEOF(*slots), rules->bucket_count);
    nexus_data_array_sort(&order, f_waterfall_slot_compare, NULL);
  }

  /* A minimum is reserved only as far as a bucket's need goes. */
  for (at = 0u; at < rules->bucket_count; at++) {
    const FaustusBucket *bucket  = &rules->buckets[slots[at].index];
    FaustusAmount        minimum = f_waterfall_own_amount(rules, figures->period, bucket, bucket->minimum);

    if (need[slots[at].index] != FAUSTUS_UNCAPPED) {
      FaustusAmount left = need[slots[at].index];

      for (index = 0u; index < at; index++) {
        if (nexus_uint128_compare(out_shares[slots[index].index].virtual_account, bucket->virtual_account)) {
          left -= wanted[slots[index].index] < left ? wanted[slots[index].index] : left;
        }
      }

      minimum = minimum < left ? minimum : left;
    }

    wanted[slots[at].index] = minimum;
  }

  /* The minimums, in the order the waterfall fills. */
  for (at = 0u; at < rules->bucket_count; at += size) {
    size = f_waterfall_group_get(slots, rules->bucket_count, at, TRUE);
    f_waterfall_give(rules, slots + at, size, wanted, &pool, parts, shares, out_shares);
  }

  for (at = 0u; at < rules->bucket_count; at += size) {
    size = f_waterfall_group_get(slots, rules->bucket_count, at, FALSE);
    f_waterfall_layer_divide(rules, figures->period, slots + at, size, income, &pool, need, wanted, parts, shares, out_shares);
  }

  /* A date whose last period this is, and whose account gets less than it lacks. */
  for (index = 0u; index < rules->bucket_count; index++) {
    NexusInt128 given = nexus_int128_from_int64(0);

    for (at = 0u; at < rules->bucket_count; at++) {
      if (nexus_uint128_compare(out_shares[at].virtual_account, out_shares[index].virtual_account)) {
        given = f_waterfall_plus(given, out_shares[at].given);
      }
    }

    if (f_waterfall_clamp(given) < short_of[index]) {
      out_shares[index].flags |= FAUSTUS_SHARE_DATE_UNMET;
    }
  }

  f_waterfall_over_tell(rules, need, out_shares);
  nexus_data_arena_release(&arena);

  return FF_NONE;
}

/* What one virtual account should have from the division, less what it has. */
typedef struct FaustusGap {
  NexusUUID   virtual_account;
  NexusInt128 amount;
} FaustusGap;

static void f_waterfall_gap_add(NexusDataList *gaps, NexusUUID virtual_account, FaustusAmount amount) {
  FaustusGap  made;
  FaustusGap *gap;
  uint_large  index = f_list_find(gaps, NEXUS_OFFSETOF(FaustusGap, virtual_account), virtual_account);
  boolean     is_exact;

  if (index < nexus_data_list_length_get(gaps)) {
    gap = (FaustusGap *)nexus_data_list_at(gaps, index);
  } else {
    made.virtual_account = virtual_account;
    made.amount          = nexus_int128_from_int64(0);
    gap                  = (FaustusGap *)nexus_data_list_append(gaps, &made);
  }

  /* Fewer than 2^32 amounts of 64 bits fit 128. */
  is_exact = nexus_int128_add(gap->amount, nexus_int128_from_int64(amount), &gap->amount);
  NEXUS_PROGRAM_INVARIANT(is_exact, "faustus: a difference left 128 bits");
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

    nexus_data_array_sort(&order, f_virtual_compare, NULL);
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

#define FAUSTUS_FORECAST_CAPACITY 64u

/* One virtual account as a forecast carries it from period to period. */
typedef struct FaustusAhead {
  NexusUUID     virtual_account;
  FaustusAmount balance;
  FaustusAmount given;
} FaustusAhead;

/* The account's place in the list, which it is added to with nothing. Unassigned is none of them. */
static FaustusAhead *f_waterfall_ahead_get(NexusDataList *accounts, NexusUUID virtual_account) {
  FaustusAhead made;
  uint_large   index = f_list_find(accounts, NEXUS_OFFSETOF(FaustusAhead, virtual_account), virtual_account);

  if (index < nexus_data_list_length_get(accounts)) {
    return (FaustusAhead *)nexus_data_list_at(accounts, index);
  }

  nexus_memory_object_clear(made);
  made.virtual_account = virtual_account;
  (void)nexus_data_list_append(accounts, &made);

  return (FaustusAhead *)nexus_data_list_at(accounts, nexus_data_list_length_get(accounts) - 1u);
}

/* Takes from each account what its schedules still have to pay through the day, from `from` on. */
static FaustusFault f_waterfall_ahead_pay(NexusDataArena *arena, NexusDataList *accounts, const FaustusCommitment *commitments,
                                          uint32 commitment_count, FaustusDay from, FaustusDay through) {
  FaustusFault fault = FF_NONE;
  uint32       index;

  for (index = 0u; fault == FF_NONE && index < commitment_count; index++) {
    const FaustusSchedule *schedule = commitments[index].schedule;
    FaustusDay             first    = from > commitments[index].since ? from : commitments[index].since;
    boolean                is_open  = from <= commitments[index].since; /* what is overdue is still to pay */
    FaustusExpected       *expected = NULL;
    uint32                 count    = 0u;
    uint32                 each;

    if (!f_schedule_spends(schedule)) {
      continue;
    }

    first = first > schedule->rhythm.start ? first : schedule->rhythm.start;

    if (first > through && !is_open) {
      continue;
    }

    fault = faustus_schedule_expected_list(arena, &commitments[index], first, through, is_open, &expected, &count);

    for (each = 0u; fault == FF_NONE && each < count; each++) {
      FaustusAhead *account = f_waterfall_ahead_get(accounts, schedule->virtual_account);

      account->balance = f_waterfall_clamp(f_waterfall_plus(nexus_int128_from_int64(account->balance), -faustus_schedule_lacking(&expected[each])));
    }
  }

  return fault;
}

/* The figures of a coming period, as the accounts stand when it begins. */
static FaustusFault f_waterfall_ahead_figures(NexusDataArena *arena, const FaustusRules *rules, const NexusDataList *accounts,
                                              const FaustusCommitment *commitments, uint32 commitment_count, const FaustusPayment *payments,
                                              uint32 payment_count, FaustusPeriodFigures *figures) {
  uint32             count  = (uint32)nexus_data_list_length_get(accounts);
  FaustusFigure     *made   = (FaustusFigure *)nexus_data_arena_allocate(arena, ((uint_large)count + 1u) * NEXUS_SIZEOF(*made));
  FaustusCommitment *coming = (FaustusCommitment *)nexus_data_arena_allocate(arena, ((uint_large)commitment_count + 1u) * NEXUS_SIZEOF(*coming));
  FaustusBill       *bills;
  FaustusFault       fault;
  uint32             bill_count = 0u;
  uint32             index;

  for (index = 0u; index < count; index++) {
    const FaustusAhead *account = (const FaustusAhead *)nexus_data_list_at_const(accounts, index);

    nexus_memory_object_clear(made[index]);
    made[index].virtual_account = account->virtual_account;
    made[index].before_spending = account->balance;
    made[index].since           = figures->period.first;
  }

  /* What is still open from before is paid already, or the running period's. */
  for (index = 0u; index < commitment_count; index++) {
    const FaustusCommitment *commitment = &commitments[index];
    FaustusExpected *kept = (FaustusExpected *)nexus_data_arena_allocate(arena, ((uint_large)commitment->kept_count + 1u) * NEXUS_SIZEOF(*kept));
    uint32           each;

    coming[index]            = *commitment;
    coming[index].since      = figures->period.first > commitment->since ? figures->period.first : commitment->since;
    coming[index].kept       = kept;
    coming[index].kept_count = 0u;

    for (each = 0u; each < commitment->kept_count; each++) {
      if (commitment->kept[each].due >= coming[index].since) {
        kept[coming[index].kept_count] = commitment->kept[each];
        coming[index].kept_count++;
      }
    }
  }

  fault = faustus_schedule_bills(coming, commitment_count, payments, payment_count, rules->periods, rules->period_count, figures->period, NULL, 0u,
                                 &bill_count);

  bills = (FaustusBill *)nexus_data_arena_allocate(arena, ((uint_large)bill_count + 1u) * NEXUS_SIZEOF(*bills));

  if (fault == FF_CAPACITY) {
    fault = faustus_schedule_bills(coming, commitment_count, payments, payment_count, rules->periods, rules->period_count, figures->period, bills,
                                   bill_count, &bill_count);
  }

  figures->accounts      = made;
  figures->account_count = count;
  figures->bills         = bills;
  figures->bill_count    = bill_count;

  return fault;
}

/* The income of a coming period: the typed one, and the single amounts of its days. */
static FaustusAmount f_waterfall_ahead_income(FaustusPeriod period, const FaustusSingle *amounts, uint32 amount_count, FaustusAmount income) {
  NexusInt128 sum = nexus_int128_from_int64(income);
  uint32      index;

  for (index = 0u; index < amount_count; index++) {
    if (amounts[index].day >= period.first && amounts[index].day <= period.last) {
      sum = f_waterfall_plus(sum, amounts[index].amount);
    }
  }

  return f_waterfall_clamp(sum);
}

FaustusFault faustus_waterfall_forecast(const FaustusRules *rules, const FaustusRuleChange *changes, uint32 change_count,
                                        const FaustusPeriodFigures *now, const FaustusCommitment *commitments, uint32 commitment_count,
                                        const FaustusPayment *payments, uint32 payment_count, const FaustusSingle *amounts, uint32 amount_count,
                                        FaustusAmount income, uint32 periods, FaustusForecast *out_forecast, uint32 capacity, uint32 *out_count) {
  NexusDataArena       arena;
  NexusDataList       *accounts;
  FaustusPeriodFigures figures = *now;
  FaustusFault         fault   = FF_NONE;
  uint32               count   = 0u;
  uint32               number;
  uint32               index;

  nexus_data_arena_initialize(&arena);
  accounts = nexus_data_list_create_in_arena(&arena, NEXUS_SIZEOF(FaustusAhead), FAUSTUS_FORECAST_CAPACITY);

  for (index = 0u; index < now->account_count; index++) {
    const FaustusFigure *each = &now->accounts[index];

    f_waterfall_ahead_get(accounts, each->virtual_account)->balance =
        f_waterfall_clamp(f_waterfall_plus(f_waterfall_plus(nexus_int128_from_int64(each->before_spending), -each->spent), -each->divided));
  }

  for (number = 0u; fault == FF_NONE && number <= periods; number++) {
    FaustusRules        ruled;
    FaustusBucketShare *shares;
    FaustusMove        *moves;
    uint32              move_count = 0u;
    uint32              room;

    if (number > 0u) {
      fault = faustus_period_containing(rules->periods, rules->period_count, figures.period.last + 1, &figures.period);
    }

    if (fault != FF_NONE) {
      break;
    }

    faustus_rules_at(&arena, rules, changes, change_count, figures.period.first, &ruled);

    if (number > 0u) {
      /* What moves when the period begins. */
      for (index = 0u; index < nexus_data_list_length_get(accounts); index++) {
        FaustusAhead account = *(const FaustusAhead *)nexus_data_list_at(accounts, index);
        NexusUUID    into    = nexus_identity_uuid_nil();

        if (faustus_waterfall_leftover(&ruled, account.virtual_account, &into) == FL_MOVE && account.balance > 0) {
          FaustusAhead *kept = f_waterfall_ahead_get(accounts, into);

          kept->balance = f_waterfall_clamp(f_waterfall_plus(nexus_int128_from_int64(kept->balance), account.balance));
          ((FaustusAhead *)nexus_data_list_at(accounts, index))->balance = 0;
        }
      }

      figures.income   = f_waterfall_ahead_income(figures.period, amounts, amount_count, income);
      figures.returned = 0;
      fault            = f_waterfall_ahead_figures(&arena, &ruled, accounts, commitments, commitment_count, payments, payment_count, &figures);
    }

    room   = ruled.bucket_count + (2u * figures.account_count) + 1u;
    shares = (FaustusBucketShare *)nexus_data_arena_allocate(&arena, (uint_large)room * NEXUS_SIZEOF(*shares));
    moves  = (FaustusMove *)nexus_data_arena_allocate(&arena, (uint_large)room * NEXUS_SIZEOF(*moves));

    if (fault == FF_NONE) {
      fault = faustus_waterfall_divide(&ruled, &figures, shares);
    }

    if (fault == FF_NONE) {
      fault = faustus_waterfall_leftovers(&ruled, &figures, moves, room, &move_count);
    }

    if (fault != FF_NONE) {
      break;
    }

    for (index = 0u; index < nexus_data_list_length_get(accounts); index++) {
      ((FaustusAhead *)nexus_data_list_at(accounts, index))->given = 0;
    }

    for (index = 0u; index < ruled.bucket_count; index++) {
      FaustusAhead *account = f_waterfall_ahead_get(accounts, shares[index].virtual_account);

      account->given   = f_waterfall_clamp(f_waterfall_plus(nexus_int128_from_int64(account->given), shares[index].given));
      account->balance = f_waterfall_clamp(f_waterfall_plus(nexus_int128_from_int64(account->balance), shares[index].given));
    }

    for (index = 0u; index < move_count; index++) {
      if (!nexus_uint128_compare(moves[index].from, faustus_ledger_unassigned_id())) {
        FaustusAhead *from = f_waterfall_ahead_get(accounts, moves[index].from);

        from->balance = f_waterfall_clamp(f_waterfall_plus(nexus_int128_from_int64(from->balance), -moves[index].amount));
      }

      if (!nexus_uint128_compare(moves[index].to, faustus_ledger_unassigned_id())) {
        FaustusAhead *taker = f_waterfall_ahead_get(accounts, moves[index].to);

        taker->balance = f_waterfall_clamp(f_waterfall_plus(nexus_int128_from_int64(taker->balance), moves[index].amount));
      }
    }

    if (nexus_data_list_length_get(accounts) > 1u) {
      NexusDataArray order =
          nexus_data_array_view_create(nexus_data_list_at(accounts, 0u), NEXUS_SIZEOF(FaustusAhead), nexus_data_list_length_get(accounts));

      nexus_data_array_sort(&order, f_virtual_compare, NULL);
    }

    /* A coming period's bills are paid within it; the running one shows what it holds now. */
    if (number > 0u) {
      fault = f_waterfall_ahead_pay(&arena, accounts, commitments, commitment_count, figures.period.first, figures.period.last);
    }

    for (index = 0u; fault == FF_NONE && index < nexus_data_list_length_get(accounts); index++) {
      FaustusAhead        *account = (FaustusAhead *)nexus_data_list_at(accounts, index);
      const FaustusTarget *target  = f_waterfall_target_find(&ruled, account->virtual_account);
      FaustusForecast      made;

      nexus_memory_object_clear(made);
      made.virtual_account = account->virtual_account;
      made.given           = account->given;
      made.period          = number;
      made.missing         = account->balance < 0 ? f_waterfall_clamp(f_waterfall_plus(nexus_int128_from_int64(0), -account->balance)) : 0;

      if (target != NULL && target->by >= figures.period.first && target->by <= figures.period.last && account->balance < target->amount) {
        made.missing = f_waterfall_clamp(f_waterfall_plus(nexus_int128_from_int64(target->amount), -account->balance));
      }

      /* Money that returns is taken as spent by the end of a coming period. */
      if (number > 0u && account->balance > 0 && faustus_waterfall_leftover(&ruled, account->virtual_account, NULL) == FL_RETURN) {
        account->balance = 0;
      }

      made.balance = account->balance;

      if (count < capacity) {
        out_forecast[count] = made;
      }

      count++;
    }

    /* The running period's open bills are paid, and what returns is spent, before the next one. */
    if (number == 0u && fault == FF_NONE) {
      fault = f_waterfall_ahead_pay(&arena, accounts, commitments, commitment_count, INT64_MIN_VAL, figures.period.last);

      for (index = 0u; index < nexus_data_list_length_get(accounts); index++) {
        FaustusAhead *account = (FaustusAhead *)nexus_data_list_at(accounts, index);

        if (account->balance > 0 && faustus_waterfall_leftover(&ruled, account->virtual_account, NULL) == FL_RETURN) {
          account->balance = 0;
        }
      }
    }
  }

  nexus_data_arena_release(&arena);

  if (fault != FF_NONE) {
    return fault;
  }

  *out_count = count;

  return count > capacity ? FF_CAPACITY : FF_NONE;
}
