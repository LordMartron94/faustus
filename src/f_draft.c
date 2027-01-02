/*
Drafts: a draft's edits laid over the rules as they are, and the look ahead under
its rules and assumptions.
*/
#include <nexus.h>

#include <faustus.h>

#include "./f_internal.h"

/* The rule as `rules` have it; a goal is there when its account has a target or a leftover rule. */
static FaustusRuleState f_draft_rule_get(const FaustusRules *rules, FaustusRuleKind kind, NexusUUID id) {
  FaustusRuleState state;
  uint32           index;

  nexus_memory_object_clear(state);
  state.id                       = id;
  state.target.virtual_account   = id;
  state.leftover.virtual_account = id;
  state.target.by                = FAUSTUS_DAY_NONE; /* zero is a day */

  for (index = 0u; kind == FRK_LAYER && index < rules->layer_count; index++) {
    if (nexus_uint128_compare(rules->layers[index].id, id)) {
      state.layer    = rules->layers[index];
      state.is_there = TRUE;
    }
  }

  for (index = 0u; kind == FRK_BUCKET && index < rules->bucket_count; index++) {
    if (nexus_uint128_compare(rules->buckets[index].id, id)) {
      state.bucket   = rules->buckets[index];
      state.is_there = TRUE;
    }
  }

  for (index = 0u; kind == FRK_GOAL && index < rules->target_count; index++) {
    if (nexus_uint128_compare(rules->targets[index].virtual_account, id)) {
      state.target   = rules->targets[index];
      state.is_there = TRUE;
    }
  }

  for (index = 0u; kind == FRK_GOAL && index < rules->leftover_count; index++) {
    if (nexus_uint128_compare(rules->leftovers[index].virtual_account, id)) {
      state.leftover = rules->leftovers[index];
      state.is_there = TRUE;
    }
  }

  return state;
}

/* Lays each value the edit changed over the rule as it is now. */
static void f_draft_merge(const FaustusDraftEdit *edit, FaustusRuleState *rule) {
  const FaustusRuleState *before = &edit->before;
  const FaustusRuleState *after  = &edit->after;

  /* What amount, points and of_income mean goes by the kind, so a change of kind takes them along. */
  boolean is_kind_changed = before->bucket.kind != after->bucket.kind;

  if (before->layer.rank != after->layer.rank) {
    rule->layer.rank = after->layer.rank;
  }

  if (!nexus_uint128_compare(before->bucket.layer, after->bucket.layer)) {
    rule->bucket.layer = after->bucket.layer;
  }

  if (!nexus_uint128_compare(before->bucket.virtual_account, after->bucket.virtual_account)) {
    rule->bucket.virtual_account = after->bucket.virtual_account;
  }

  if (is_kind_changed) {
    rule->bucket.kind = after->bucket.kind;
  }

  if (is_kind_changed || before->bucket.amount != after->bucket.amount) {
    rule->bucket.amount = after->bucket.amount;
  }

  if (before->bucket.minimum != after->bucket.minimum) {
    rule->bucket.minimum = after->bucket.minimum;
  }

  if (is_kind_changed || before->bucket.points != after->bucket.points) {
    rule->bucket.points = after->bucket.points;
  }

  if (before->bucket.weight != after->bucket.weight) {
    rule->bucket.weight = after->bucket.weight;
  }

  if (before->bucket.priority != after->bucket.priority) {
    rule->bucket.priority = after->bucket.priority;
  }

  if (is_kind_changed || before->bucket.of_income != after->bucket.of_income) {
    rule->bucket.of_income = after->bucket.of_income;
  }

  if (before->bucket.own_period.every != after->bucket.own_period.every || before->bucket.own_period.unit != after->bucket.own_period.unit ||
      before->bucket.own_period.start != after->bucket.own_period.start) {
    rule->bucket.own_period = after->bucket.own_period;
  }

  if (before->target.amount != after->target.amount) {
    rule->target.amount = after->target.amount;
  }

  if (before->target.by != after->target.by) {
    rule->target.by = after->target.by;
  }

  if (before->leftover.rule != after->leftover.rule) {
    rule->leftover.rule = after->leftover.rule;
  }

  if (!nexus_uint128_compare(before->leftover.to, after->leftover.to)) {
    rule->leftover.to = after->leftover.to;
  }
}

/* Whether the rules of `from`, and of each later period a change still to come begins, pass with the changes. */
static FaustusFault f_draft_fit(NexusDataArena *arena, const FaustusRules *now, const FaustusRuleChange *changes, uint32 change_count,
                                const FaustusChart *chart, FaustusDay from) {
  FaustusRules then;
  FaustusFault fault;
  uint32       index;

  faustus_rules_at(arena, now, changes, change_count, from, &then);
  fault = faustus_waterfall_rules_check(&then, chart, NULL);

  for (index = 0u; fault == FF_NONE && index < change_count; index++) {
    if (!changes[index].applied && changes[index].from > from) {
      faustus_rules_at(arena, now, changes, change_count, changes[index].from, &then);
      fault = faustus_waterfall_rules_check(&then, chart, NULL);
    }
  }

  return fault;
}

void faustus_draft_lay(NexusDataArena *arena, const FaustusRules *now, const FaustusRuleChange *changes, uint32 change_count,
                       const FaustusChart *chart, FaustusDay from, const FaustusDraftEdit *edits, uint32 edit_count, FaustusRuleChange *out_laid,
                       uint32 *out_edits, uint32 *out_count, FaustusFault *out_faults) {
  uint_large         room    = (uint_large)change_count + edit_count + 1u;
  FaustusRuleChange *all     = (FaustusRuleChange *)nexus_data_arena_allocate(arena, room * NEXUS_SIZEOF(*all));
  FaustusRuleChange *merged  = (FaustusRuleChange *)nexus_data_arena_allocate(arena, ((uint_large)edit_count + 1u) * NEXUS_SIZEOF(*merged));
  boolean           *is_laid = (boolean *)nexus_data_arena_allocate(arena, ((uint_large)edit_count + 1u) * NEXUS_SIZEOF(*is_laid));
  FaustusRules       base;
  uint32             count = 0u;
  uint32             index;

  faustus_rules_at(arena, now, changes, change_count, from, &base);

  for (index = 0u; index < change_count; index++) {
    all[index] = changes[index];
  }

  for (index = 0u; index < edit_count; index++) {
    const FaustusDraftEdit *edit    = &edits[index];
    NexusUUID               id      = edit->before.is_there ? edit->before.id : edit->after.id;
    FaustusRuleState        current = f_draft_rule_get(&base, edit->kind, id);
    FaustusRuleChange      *change  = &merged[index];

    nexus_memory_object_clear(*change);
    change->kind      = edit->kind;
    change->from      = from;
    change->before    = current;
    change->after     = edit->after;
    is_laid[index]    = FALSE;
    out_faults[index] = FF_NONE;

    if (edit->before.is_there && !current.is_there) {
      out_faults[index] = FF_DRAFT_GONE;
    } else if (!edit->before.is_there && current.is_there && edit->kind != FRK_GOAL) {
      out_faults[index] = FF_DRAFT_THERE;
    } else if (edit->after.is_there && current.is_there) {
      change->after = current;
      f_draft_merge(edit, &change->after);
    }
  }

  /* One by one, as they will be made: those that wait for another are tried again. */
  for (;;) {
    boolean is_moved = FALSE;

    for (index = 0u; index < edit_count; index++) {
      FaustusFault fault;

      if (is_laid[index] || out_faults[index] == FF_DRAFT_GONE || out_faults[index] == FF_DRAFT_THERE) {
        continue;
      }

      all[change_count + count]       = merged[index];
      all[change_count + count].order = (UINT32_MAX_VAL - edit_count) + count;
      fault                           = f_draft_fit(arena, now, all, change_count + count + 1u, chart, from);
      out_faults[index]               = fault;

      if (fault == FF_NONE) {
        out_laid[count]  = all[change_count + count];
        out_edits[count] = index;
        is_laid[index]   = TRUE;
        is_moved         = TRUE;
        count++;
      }
    }

    if (!is_moved) {
      break;
    }
  }

  *out_count = count;
}

/* Whether the draft looks at the schedule's income: it comes into the waterfall, in the rules' currency. */
static boolean f_draft_is_income(const FaustusSchedule *schedule, FaustusCurrency currency) {
  return schedule->income && !schedule->repays && schedule->currency == currency &&
         (nexus_identity_uuid_is_nil(schedule->virtual_account) || nexus_uint128_compare(schedule->virtual_account, faustus_ledger_unassigned_id()));
}

/* When a debt is repaid under the case's extras; a repaid one is free today. */
static FaustusFault f_draft_outlook(const FaustusDraftDebt *debt, FaustusDay today, FaustusDebtOutlook *out_outlook) {
  FaustusExtra extras[2];
  uint32       count = 0u;

  out_outlook->free_on  = today;
  out_outlook->interest = 0;

  if (debt->owed <= 0) {
    return FF_NONE;
  }

  out_outlook->free_on = FAUSTUS_DAY_NONE;

  if (debt->term_count == 0u) {
    return FF_NONE;
  }

  nexus_memory_object_clear(extras[0]);
  nexus_memory_object_clear(extras[1]);

  if (debt->each > 0 || debt->planned > 0) {
    extras[count].debt          = debt->debt;
    extras[count].amount        = debt->each > 0 ? debt->each : debt->planned;
    extras[count].with_payments = TRUE;
    count++;
  }

  if (debt->once > 0) {
    extras[count].debt         = debt->debt;
    extras[count].amount       = debt->once;
    extras[count].rhythm.start = today + 1;
    count++;
  }

  return faustus_debt_project(debt->terms, debt->term_count, debt->owed, today, extras, count, out_outlook);
}

/*
The schedules as the case has them: assumed amounts in place, a debt's payments
ending when it is repaid, and the assumed extra payments as schedules of their own.
*/
static uint32 f_draft_commitments(NexusDataArena *arena, const FaustusDraftBooks *books, const FaustusDraftCase *tried,
                                  const FaustusDebtOutlook *outlooks, FaustusCommitment **out_commitments) {
  uint_large         room  = ((uint_large)books->commitment_count * 2u) + tried->debt_count + 1u;
  FaustusCommitment *made  = (FaustusCommitment *)nexus_data_arena_allocate(arena, room * NEXUS_SIZEOF(*made));
  FaustusSchedule   *own   = (FaustusSchedule *)nexus_data_arena_allocate(arena, room * NEXUS_SIZEOF(*own));
  uint32             count = 0u;
  uint32             index;
  uint32             other;

  for (index = 0u; index < books->commitment_count; index++) {
    FaustusCommitment commitment = books->commitments[index];
    FaustusSchedule   schedule   = *commitment.schedule;
    boolean           is_dropped = FALSE;

    for (other = 0u; other < tried->schedule_count; other++) {
      if (nexus_uint128_compare(tried->schedules[other].schedule, schedule.id)) {
        is_dropped             = tried->schedules[other].amount <= 0;
        schedule.amount        = tried->schedules[other].amount;
        commitment.price_count = 0u;
      }
    }

    for (other = 0u; schedule.repays && other < tried->debt_count; other++) {
      FaustusDay free_on = outlooks[other].free_on;

      if (nexus_uint128_compare(tried->debts[other].debt, schedule.to_account) && free_on != FAUSTUS_DAY_NONE && schedule.end != FAUSTUS_DAY_NEVER &&
          (schedule.end == FAUSTUS_DAY_NONE || free_on < schedule.end)) {
        schedule.end = free_on;
        is_dropped   = is_dropped || free_on < schedule.rhythm.start;
      }
    }

    if (is_dropped) {
      continue;
    }

    own[count]          = schedule;
    commitment.schedule = &own[count];
    made[count]         = commitment;
    count++;
  }

  for (other = 0u; other < tried->debt_count; other++) {
    const FaustusDraftDebt *debt   = &tried->debts[other];
    NexusUUID               source = debt->extra_account;
    uint32                  stored = count;

    for (index = 0u; debt->owed > 0 && index < stored; index++) {
      const FaustusSchedule *required = made[index].schedule;

      if (!required->repays || !nexus_uint128_compare(required->to_account, debt->debt)) {
        continue;
      }

      if (nexus_identity_uuid_is_nil(source)) {
        source = required->virtual_account;
      }

      if (debt->each <= 0) {
        continue;
      }

      nexus_memory_object_clear(made[count]);
      own[count]                 = *required;
      own[count].id              = nexus_identity_uuid_nil();
      own[count].amount          = debt->each;
      own[count].virtual_account = nexus_identity_uuid_is_nil(debt->extra_account) ? required->virtual_account : debt->extra_account;
      made[count].schedule       = &own[count];
      made[count].since          = made[index].since > books->today ? made[index].since : books->today + 1;
      count++;
    }

    if (debt->owed > 0 && debt->once > 0) {
      nexus_memory_object_clear(made[count]);
      nexus_memory_object_clear(own[count]);
      own[count].to_account      = debt->debt;
      own[count].virtual_account = source;
      own[count].currency        = debt->currency;
      own[count].amount          = debt->once;
      own[count].rhythm.start    = books->today + 1;
      own[count].rhythm.every    = 1u;
      own[count].rhythm.unit     = FRU_MONTHS;
      own[count].end             = FAUSTUS_DAY_NONE;
      own[count].count           = 1u;
      own[count].repays          = TRUE;
      made[count].schedule       = &own[count];
      made[count].since          = books->today;
      count++;
    }
  }

  *out_commitments = made;

  return count;
}

/*
What the income schedules still bring in each of the periods + 1 periods from the
running one. What was due earlier in the running period and is neither received
nor skipped is still expected.
*/
static FaustusFault f_draft_income_expected(NexusDataArena *arena, const FaustusDraftBooks *books, const FaustusCommitment *commitments, uint32 count,
                                            const FaustusPeriod *periods, uint32 period_count, FaustusAmount *out_incomes) {
  FaustusFault fault = FF_NONE;
  uint32       period;
  uint32       index;

  for (period = 0u; fault == FF_NONE && period < period_count; period++) {
    FaustusDay first = periods[period].first;
    FaustusDay last  = periods[period].last;

    out_incomes[period] = 0;

    for (index = 0u; fault == FF_NONE && index < count; index++) {
      const FaustusCommitment *commitment = &commitments[index];
      FaustusDay               from       = first > commitment->since ? first : commitment->since;
      FaustusExpected         *expected;
      uint32                   found = 0u;
      uint32                   each;

      from = from > commitment->schedule->rhythm.start ? from : commitment->schedule->rhythm.start;

      if (!f_draft_is_income(commitment->schedule, books->rules->currency) || from > last) {
        continue;
      }

      fault = faustus_schedule_expected_list(arena, commitment, from, last, FALSE, &expected, &found);

      for (each = 0u; fault == FF_NONE && each < found; each++) {
        out_incomes[period] += faustus_schedule_lacking(&expected[each]);
      }
    }
  }

  return fault;
}

/* What a period of the latest rule receives of an average of a month. */
static FaustusFault f_draft_income_share(const FaustusDraftBooks *books, FaustusAmount monthly, FaustusAmount *out_share) {
  const FaustusRhythm *rhythm = &books->rules->periods[books->rules->period_count - 1u].rhythm;
  NexusInt128          scaled = nexus_int128_from_int64(0);
  boolean              is_exact;

  /* The product of two 64-bit numbers fits 128 bits. */
  is_exact = nexus_int128_multiply(nexus_int128_from_int64(monthly),
                                   nexus_int128_from_int64((int64)rhythm->every * f_period_units_a_year(FRU_MONTHS)), &scaled);
  NEXUS_PROGRAM_INVARIANT(is_exact, "faustus: a product of 64 bits left 128");

  return f_money_quotient_round(scaled, nexus_int128_from_int64(f_period_units_a_year(rhythm->unit)), out_share);
}

/* The targets of the last period's rules, each with the first period at whose end its account holds it. */
static void f_draft_targets(NexusDataArena *arena, const FaustusDraftBooks *books, const FaustusDraftCase *tried, FaustusDay last,
                            FaustusDraftView *view) {
  FaustusDraftTarget *targets;
  FaustusRules        then;
  uint32              index;
  uint32              row;

  faustus_rules_at(arena, books->rules, tried->changes, tried->change_count, last, &then);
  targets = (FaustusDraftTarget *)nexus_data_arena_allocate(arena, ((uint_large)then.target_count + 1u) * NEXUS_SIZEOF(*targets));

  for (index = 0u; index < then.target_count; index++) {
    targets[index].target  = then.targets[index];
    targets[index].reached = FAUSTUS_DRAFT_NEVER;

    for (row = 0u; view->rows != NULL && row < view->row_count; row++) {
      if (nexus_uint128_compare(view->rows[row].virtual_account, then.targets[index].virtual_account) &&
          view->rows[row].balance >= then.targets[index].amount) {
        targets[index].reached = view->rows[row].period;

        break;
      }
    }
  }

  view->targets      = targets;
  view->target_count = then.target_count;
}

FaustusFault faustus_draft_forecast(NexusDataArena *arena, const FaustusDraftBooks *books, const FaustusDraftCase *tried, uint32 periods,
                                    FaustusDraftView *out_view) {
  uint_large          listed    = (uint_large)periods + 1u;
  FaustusPeriod      *stretches = (FaustusPeriod *)nexus_data_arena_allocate(arena, listed * NEXUS_SIZEOF(*stretches));
  FaustusAmount      *incomes   = (FaustusAmount *)nexus_data_arena_allocate(arena, listed * NEXUS_SIZEOF(*incomes));
  FaustusSingle      *singles   = (FaustusSingle *)nexus_data_arena_allocate(arena, listed * NEXUS_SIZEOF(*singles));
  FaustusDebtOutlook *outlooks =
      (FaustusDebtOutlook *)nexus_data_arena_allocate(arena, ((uint_large)tried->debt_count + 1u) * NEXUS_SIZEOF(*outlooks));
  FaustusPeriodFigures figures     = *books->now;
  FaustusCommitment   *commitments = NULL;
  FaustusBill         *bills       = NULL;
  FaustusForecast     *rows        = NULL;
  FaustusFault         fault       = FF_NONE;
  FaustusAmount        coming      = 0;

  uint32  commitment_count;
  uint32  bill_count = 0u;
  uint32  row_count  = 0u;
  uint32  index;
  boolean is_expected = FALSE;
  boolean is_unknown  = FALSE;

  nexus_memory_object_clear(*out_view);

  for (index = 0u; fault == FF_NONE && index < tried->debt_count; index++) {
    fault = f_draft_outlook(&tried->debts[index], books->today, &outlooks[index]);
  }

  stretches[0] = books->now->period;

  for (index = 1u; fault == FF_NONE && index <= periods; index++) {
    fault = faustus_period_containing(books->rules->periods, books->rules->period_count, stretches[index - 1u].last + 1, &stretches[index]);
  }

  if (fault != FF_NONE) {
    return fault;
  }

  /* An income schedule assumed away still says that income is expected from schedules. */
  for (index = 0u; !tried->income_typed && index < books->commitment_count; index++) {
    is_expected = is_expected || f_draft_is_income(books->commitments[index].schedule, books->rules->currency);
  }

  commitment_count = f_draft_commitments(arena, books, tried, outlooks, &commitments);

  if (is_expected) {
    fault = f_draft_income_expected(arena, books, commitments, commitment_count, stretches, periods + 1u, incomes);

    if (fault != FF_NONE) {
      return fault;
    }

    incomes[0] += books->now->income;

    for (index = 1u; index <= periods; index++) {
      singles[index - 1u].day    = stretches[index].first;
      singles[index - 1u].amount = incomes[index];
    }
  } else {
    is_unknown = !tried->income_typed && books->income_monthly <= 0;
    coming     = tried->income_typed ? tried->income : 0;

    if (!tried->income_typed && !is_unknown) {
      fault = f_draft_income_share(books, books->income_monthly, &coming);

      if (fault != FF_NONE) {
        return fault;
      }
    }

    for (index = 0u; index <= periods; index++) {
      incomes[index] = coming;
    }

    /* The running period keeps what has already arrived when that is more. */
    if (!tried->income_typed && books->now->income > coming) {
      incomes[0] = books->now->income;
    }
  }

  figures.income = incomes[0];
  fault          = faustus_schedule_bills(commitments, commitment_count, books->payments, books->payment_count, books->rules->periods,
                                          books->rules->period_count, figures.period, NULL, 0u, &bill_count);

  if (fault == FF_CAPACITY) {
    bills = (FaustusBill *)nexus_data_arena_allocate(arena, (uint_large)bill_count * NEXUS_SIZEOF(*bills));
    fault = faustus_schedule_bills(commitments, commitment_count, books->payments, books->payment_count, books->rules->periods,
                                   books->rules->period_count, figures.period, bills, bill_count, &bill_count);
  }

  figures.bills      = bills;
  figures.bill_count = bill_count;

  if (fault == FF_NONE) {
    fault = faustus_waterfall_forecast(books->rules, tried->changes, tried->change_count, &figures, commitments, commitment_count, books->payments,
                                       books->payment_count, singles, is_expected ? periods : 0u, coming, periods, NULL, 0u, &row_count);
  }

  if (fault == FF_CAPACITY) {
    rows  = (FaustusForecast *)nexus_data_arena_allocate(arena, (uint_large)row_count * NEXUS_SIZEOF(*rows));
    fault = faustus_waterfall_forecast(books->rules, tried->changes, tried->change_count, &figures, commitments, commitment_count, books->payments,
                                       books->payment_count, singles, is_expected ? periods : 0u, coming, periods, rows, row_count, &row_count);
  }

  if (fault != FF_NONE) {
    return fault;
  }

  for (index = 0u; is_unknown && rows != NULL && index < row_count; index++) {
    rows[index].missing = 0;
  }

  out_view->rows            = rows;
  out_view->row_count       = row_count;
  out_view->incomes         = incomes;
  out_view->debts           = outlooks;
  out_view->income_expected = is_expected;
  out_view->income_unknown  = is_unknown;
  f_draft_targets(arena, books, tried, stretches[periods].first, out_view);

  return FF_NONE;
}
