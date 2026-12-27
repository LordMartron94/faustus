/*
Debts and claims. One simulation day by day answers when a debt is repaid and
what it costs, what payment finishes in time and what an order of repayment
does; the rest is what happens to a debt as ledger lines.
*/
#include <nexus.h>

#include <faustus.h>

#include "./f_internal.h"

#define FAUSTUS_DEBT_YEAR_DAYS  365
#define FAUSTUS_DEBT_MILLIONTHS 1000000
/* How far a projection looks: a hundred years. */
#define FAUSTUS_DEBT_HORIZON 36525

/* One debt as the simulation has it. */
typedef struct FaustusDebtState {
  const FaustusDebtTerms *terms;
  NexusUUID               debt;
  FaustusAmount           owed;
  FaustusAmount           overdue;
  FaustusAmount           interest;
  FaustusAmount           lowered; /* the payment after extra repayment lowered it; 0: the terms' */

  FaustusDay accrued; /* interest runs from here */
  FaustusDay free_on;
  uint32     term_count;
  boolean    is_runaway; /* it outgrew what can be counted: it is never repaid */
} FaustusDebtState;

/* The terms in force on a day: the latest from on or before it; before the first, the first. NULL for none. */
static const FaustusDebtTerms *f_debt_terms_at(const FaustusDebtTerms *terms, uint32 count, FaustusDay day) {
  const FaustusDebtTerms *found = NULL;
  const FaustusDebtTerms *first = NULL;
  uint32                  index;

  for (index = 0u; index < count; index++) {
    if (terms[index].from <= day && (found == NULL || terms[index].from >= found->from)) {
      found = &terms[index];
    }

    if (first == NULL || terms[index].from < first->from) {
      first = &terms[index];
    }
  }

  return found == NULL ? first : found;
}

/* TRUE when a rhythm names the day; one that never repeats names its start. */
static boolean f_debt_is_due(const FaustusRhythm *rhythm, FaustusDay day) {
  int64      number = 0;
  FaustusDay found  = 0;

  if (rhythm->every == 0u) {
    return day == rhythm->start;
  }

  return day >= rhythm->start && f_period_number(rhythm, day, &number) && f_period_occurrence(rhythm, number, &found) && found == day;
}

/*
The interest of an amount from one day to another: each stretch at the rate of
the terms in force in it, rounded once.
*/
static FaustusFault f_debt_interest_between(const FaustusDebtTerms *terms, uint32 term_count, FaustusAmount owed, FaustusDay since, FaustusDay until,
                                            FaustusAmount *out_interest) {
  NexusInt128 scaled = nexus_int128_from_int64(0);
  FaustusDay  at     = since;

  for (;;) {
    const FaustusDebtTerms *in_force = f_debt_terms_at(terms, term_count, at);
    FaustusDay              next     = until;
    NexusInt128             part     = nexus_int128_from_int64(0);
    boolean                 is_exact;
    uint32                  index;

    if (in_force == NULL || at >= until) {
      break;
    }

    for (index = 0u; index < term_count; index++) {
      next = terms[index].from > at && terms[index].from < next ? terms[index].from : next;
    }

    is_exact = nexus_int128_multiply(nexus_int128_from_int64(owed), nexus_int128_from_int64((int64)in_force->rate_millionths), &part) &&
               nexus_int128_multiply(part, nexus_int128_from_int64((int64)next - at), &part) && nexus_int128_add(scaled, part, &scaled);

    if (!is_exact) {
      return FF_OVERFLOW;
    }

    at = next;
  }

  return f_money_quotient_round(scaled, nexus_int128_from_int64((int64)FAUSTUS_DEBT_MILLIONTHS * FAUSTUS_DEBT_YEAR_DAYS), out_interest);
}

/* Adds the interest up to a day to what is owed, or marks the debt as run away. */
static void f_debt_accrue(FaustusDebtState *state, FaustusDay day) {
  FaustusAmount interest = 0;
  FaustusFault  fault;

  if (day <= state->accrued) {
    return;
  }

  fault = f_debt_interest_between(state->terms, state->term_count, state->owed, state->accrued, day, &interest);

  if (fault != FF_NONE || interest > INT64_MAX_VAL - state->owed || interest > INT64_MAX_VAL - state->interest) {
    state->is_runaway = TRUE;

    return;
  }

  state->owed += interest;
  state->interest += interest;
  state->accrued = day;
}

/* Takes an amount off what is owed; returns what was not needed. */
static FaustusAmount f_debt_pay(FaustusDebtState *state, FaustusAmount amount, FaustusDay day) {
  FaustusAmount paid = amount < state->owed ? amount : state->owed;

  state->owed -= paid;
  state->overdue -= paid < state->overdue ? paid : state->overdue;

  if (state->owed == 0) {
    state->free_on = day;
  }

  return amount - paid;
}

/* The payment the terms of a day ask, 0 when the day is none of theirs. */
static FaustusAmount f_debt_required(const FaustusDebtState *state, FaustusDay day) {
  const FaustusDebtTerms *terms = f_debt_terms_at(state->terms, state->term_count, day);

  if (terms == NULL || state->is_runaway || terms->pause || !f_debt_is_due(&terms->rhythm, day)) {
    return 0;
  }

  return state->lowered > 0 ? state->lowered : terms->payment;
}

static FaustusDay f_debt_end_find(const FaustusDebtState *start, FaustusDay today, FaustusDay day);

/* The payment that, after `day`, repays what is owed by `by`, found by halving; 0 when none does. */
static FaustusAmount f_debt_payment_find(const FaustusDebtState *start, FaustusDay day, FaustusDay by) {
  FaustusDebtState trial = *start;
  FaustusAmount    low   = 1;
  FaustusAmount    high  = start->owed;
  uint32           step;

  /* A payment of all that is owed and its interest to the end is enough if any is. */
  for (step = 0u; step < 8u; step++) {
    trial.lowered = high;

    if (f_debt_end_find(&trial, day, by) != FAUSTUS_DAY_NONE) {
      break;
    }

    if (step == 7u || high > INT64_MAX_VAL / 2) {
      return 0;
    }

    high *= 2;
  }

  for (;;) {
    FaustusAmount middle = low + ((high - low) / 2);

    if (low >= high) {
      break;
    }

    trial.lowered = middle;

    if (f_debt_end_find(&trial, day, by) != FAUSTUS_DAY_NONE) {
      high = middle;
    } else {
      low = middle + 1;
    }
  }

  return high;
}

/* The first day after `after` on which the terms in force ask a payment; FAUSTUS_DAY_NONE when there is none until `until`. */
static FaustusDay f_debt_next_due(const FaustusDebtState *state, FaustusDay after, FaustusDay until) {
  FaustusDay first = after + 1;

  for (;;) {
    const FaustusDebtTerms *terms  = f_debt_terms_at(state->terms, state->term_count, first);
    FaustusDay              next   = until + 1; /* where later terms take over */
    FaustusDay              found  = FAUSTUS_DAY_NONE;
    int64                   number = 0;
    uint32                  index;

    if (first > until || terms == NULL) {
      return FAUSTUS_DAY_NONE;
    }

    for (index = 0u; index < state->term_count; index++) {
      next = state->terms[index].from > first && state->terms[index].from < next ? state->terms[index].from : next;
    }

    if (!terms->pause && first <= terms->rhythm.start) {
      found = terms->rhythm.start;
    } else if (!terms->pause && terms->rhythm.every != 0u && f_period_number(&terms->rhythm, first, &number) &&
               f_period_occurrence(&terms->rhythm, number, &found) && found < first && !f_period_occurrence(&terms->rhythm, number + 1, &found)) {
      found = FAUSTUS_DAY_NONE;
    }

    if (found != FAUSTUS_DAY_NONE && found >= first && found < next) {
      return found;
    }

    first = next;
  }
}

/* Runs the required payments alone from the day after `today` until `day`; FAUSTUS_DAY_NONE when it is still owed then. */
static FaustusDay f_debt_end_find(const FaustusDebtState *start, FaustusDay today, FaustusDay day) {
  FaustusDebtState state = *start;
  FaustusDay       at    = today;

  for (;;) {
    at = f_debt_next_due(&state, at, day);

    if (at == FAUSTUS_DAY_NONE) {
      break;
    }

    f_debt_accrue(&state, at);

    if (state.is_runaway) {
      break;
    }

    (void)f_debt_pay(&state, f_debt_required(&state, at), at);

    if (state.owed == 0) {
      return at;
    }
  }

  return FAUSTUS_DAY_NONE;
}

/* Extra money paid on a day, lowering the later payments where the terms say so; returns what was not needed. */
static FaustusAmount f_debt_extra_pay(FaustusDebtState *state, FaustusAmount amount, FaustusDay day) {
  const FaustusDebtTerms *terms = f_debt_terms_at(state->terms, state->term_count, day);
  FaustusDay              end   = FAUSTUS_DAY_NONE;
  FaustusAmount           left;

  f_debt_accrue(state, day);

  if (state->is_runaway) {
    return amount;
  }

  if (terms != NULL && terms->extra_lowers_payment) {
    end = f_debt_end_find(state, day, day + FAUSTUS_DEBT_HORIZON);
  }

  left = f_debt_pay(state, amount, day);

  if (end != FAUSTUS_DAY_NONE && state->owed > 0) {
    FaustusAmount payment = f_debt_payment_find(state, day, end);

    state->lowered = payment > 0 ? payment : state->lowered;
  }

  return left;
}

static void f_debt_state_start(FaustusDebtState *state, const FaustusDebtTerms *terms, uint32 term_count, NexusUUID debt, FaustusAmount owed,
                               FaustusDay today) {
  nexus_memory_object_clear(*state);
  state->terms      = terms;
  state->term_count = term_count;
  state->debt       = debt;
  state->owed       = owed;
  state->accrued    = today;
  state->free_on    = owed > 0 ? FAUSTUS_DAY_NONE : today;
}

FaustusFault faustus_debt_project(const FaustusDebtTerms *terms, uint32 term_count, FaustusAmount owed, FaustusDay today, const FaustusExtra *extras,
                                  uint32 extra_count, FaustusDebtOutlook *out_outlook) {
  FaustusDebtState state;
  FaustusDay       day;

  NEXUS_PROGRAM_PRECONDITION_ALWAYS(terms != NULL && term_count > 0u, "faustus: a debt without terms");
  NEXUS_PROGRAM_PRECONDITION_ALWAYS(owed > 0, "faustus: nothing is owed");

  f_debt_state_start(&state, terms, term_count, terms[0].debt, owed, today);

  for (day = today + 1; state.owed > 0 && !state.is_runaway && day <= today + FAUSTUS_DEBT_HORIZON; day++) {
    FaustusAmount required = f_debt_required(&state, day);
    uint32        index;

    if (required > 0) {
      f_debt_accrue(&state, day);

      if (!state.is_runaway) {
        (void)f_debt_pay(&state, required, day);
      }
    }

    for (index = 0u; state.owed > 0 && !state.is_runaway && index < extra_count; index++) {
      boolean is_due = extras[index].with_payments ? required > 0 : f_debt_is_due(&extras[index].rhythm, day);

      if (nexus_uint128_compare(extras[index].debt, state.debt) && is_due) {
        (void)f_debt_extra_pay(&state, extras[index].amount, day);
      }
    }
  }

  out_outlook->free_on  = state.free_on;
  out_outlook->interest = state.interest;

  return FF_NONE;
}

FaustusFault f_debt_required_payments(const FaustusDebtTerms *terms, uint32 term_count, FaustusAmount owed, FaustusDay today, FaustusDay paused_until,
                                      FaustusAmount *out_payments, uint32 day_count) {
  FaustusDebtState state;
  uint32           offset;

  f_debt_state_start(&state, terms, term_count, terms[0].debt, owed, today);

  for (offset = 1u; state.owed > 0 && !state.is_runaway && offset < day_count; offset++) {
    FaustusDay    day      = today + (FaustusDay)offset;
    FaustusAmount required = day <= paused_until ? 0 : f_debt_required(&state, day);

    if (required > 0) {
      f_debt_accrue(&state, day);

      if (!state.is_runaway) {
        out_payments[offset] = required - f_debt_pay(&state, required, day);
      }
    }
  }

  return state.is_runaway ? FF_OVERFLOW : FF_NONE;
}

FaustusFault faustus_debt_payment_by(const FaustusDebtTerms *terms, uint32 term_count, FaustusAmount owed, FaustusDay today, FaustusDay by,
                                     FaustusAmount *out_payment) {
  FaustusDebtState state;

  NEXUS_PROGRAM_PRECONDITION_ALWAYS(terms != NULL && term_count > 0u, "faustus: a debt without terms");
  NEXUS_PROGRAM_PRECONDITION_ALWAYS(owed > 0, "faustus: nothing is owed");

  f_debt_state_start(&state, terms, term_count, terms[0].debt, owed, today);

  if (by > today + FAUSTUS_DEBT_HORIZON) {
    by = today + FAUSTUS_DEBT_HORIZON;
  }

  *out_payment = f_debt_payment_find(&state, today, by);

  return *out_payment == 0 ? FF_DEBT_UNPAYABLE : FF_NONE;
}

FaustusFault faustus_debt_split(const FaustusDebtTerms *terms, uint32 term_count, FaustusAmount owed, FaustusDay last_paid, FaustusDay paid,
                                FaustusAmount payment, FaustusAmount *out_interest, FaustusAmount *out_repaid) {
  FaustusAmount interest = 0;
  FaustusFault  fault    = FF_NONE;

  if (owed > 0 && paid > last_paid) {
    fault = f_debt_interest_between(terms, term_count, owed, last_paid, paid, &interest);
  }

  interest      = interest < payment ? interest : payment;
  *out_interest = interest;
  *out_repaid   = payment - interest;

  return fault;
}

/* Whether extra money goes to one debt before another. */
static boolean f_debt_precedes(const FaustusDebtState *first, const FaustusDebtState *second, FaustusDebtOrder order, FaustusDay day) {
  const FaustusDebtTerms *one   = f_debt_terms_at(first->terms, first->term_count, day);
  const FaustusDebtTerms *other = f_debt_terms_at(second->terms, second->term_count, day);

  if (order == FDO_HIGHEST_INTEREST) {
    uint32 rate  = one == NULL ? 0u : one->rate_millionths;
    uint32 least = other == NULL ? 0u : other->rate_millionths;

    return rate > least;
  }

  return order == FDO_SMALLEST_FIRST && first->owed < second->owed;
}

FaustusFault faustus_debt_order(const FaustusDebtOwed *debts, uint32 debt_count, FaustusDebtOrder order, FaustusAmount extra,
                                const FaustusPeriodRule *rules, uint32 rule_count, FaustusDay today, FaustusDebtOutlook *out_outlooks) {
  NexusDataArena    arena;
  FaustusDebtState *states;
  uint32           *ranks;
  FaustusFault      fault = FF_NONE;
  FaustusPeriod     period;
  FaustusDay        day;
  uint32            open = 0u;
  uint32            index;

  NEXUS_PROGRAM_PRECONDITION_ALWAYS(order < FDO_COUNT, "faustus: not an order of debts");

  nexus_data_arena_initialize(&arena);
  states = (FaustusDebtState *)nexus_data_arena_allocate(&arena, ((uint_large)debt_count + 1u) * NEXUS_SIZEOF(*states));
  ranks  = (uint32 *)nexus_data_arena_allocate(&arena, ((uint_large)debt_count + 1u) * NEXUS_SIZEOF(*ranks));

  for (index = 0u; index < debt_count; index++) {
    f_debt_state_start(&states[index], debts[index].terms, debts[index].term_count, debts[index].debt, debts[index].owed, today);
    states[index].overdue = debts[index].overdue;
    open += states[index].owed > 0 ? 1u : 0u;
  }

  /* The order as of today: an insertion sort, which keeps equals as listed. */
  for (index = 0u; index < debt_count; index++) {
    uint32 at;

    for (at = index; at > 0u; at--) {
      if (!f_debt_precedes(&states[index], &states[ranks[at - 1u]], order, today)) {
        break;
      }

      ranks[at] = ranks[at - 1u];
    }

    ranks[at] = index;
  }

  fault = faustus_period_containing(rules, rule_count, today, &period);

  for (day = today + 1; fault == FF_NONE && open > 0u && day <= today + FAUSTUS_DEBT_HORIZON; day++) {
    FaustusAmount left = 0;
    uint32        pass;

    if (day > period.last) {
      fault = faustus_period_containing(rules, rule_count, day, &period);
      left  = extra;
    }

    for (index = 0u; fault == FF_NONE && index < debt_count; index++) {
      FaustusAmount required = states[index].owed > 0 ? f_debt_required(&states[index], day) : 0;

      if (required > 0) {
        f_debt_accrue(&states[index], day);

        if (!states[index].is_runaway) {
          (void)f_debt_pay(&states[index], required, day);
          open -= states[index].owed == 0 ? 1u : 0u;
        }
      }
    }

    /* What is overdue first, then each in turn. */
    for (pass = 0u; pass < 2u; pass++) {
      for (index = 0u; fault == FF_NONE && left > 0 && index < debt_count; index++) {
        FaustusDebtState *state = &states[ranks[index]];
        FaustusAmount     share = pass == 0u && state->overdue < left ? state->overdue : left;

        if (state->owed == 0 || state->is_runaway || share == 0) {
          continue;
        }

        left -= share - f_debt_extra_pay(state, share, day);
        open -= state->owed == 0 ? 1u : 0u;
      }
    }
  }

  for (index = 0u; index < debt_count; index++) {
    out_outlooks[index].free_on  = states[index].free_on;
    out_outlooks[index].interest = states[index].interest;
  }

  nexus_data_arena_release(&arena);

  return fault;
}

/* The line of the debt itself. */
static FaustusLine f_debt_line(NexusUUID debt, FaustusCurrency currency, FaustusAmount amount) {
  return faustus_ledger_line_other(FAK_DEBT, debt, nexus_identity_uuid_nil(), currency, amount);
}

FaustusFault faustus_debt_interest_lines(const NexusUUID *debt, boolean is_claim, NexusUUID category, FaustusCurrency currency,
                                         FaustusAmount interest, FaustusLine out_lines[FAUSTUS_DEBT_INTEREST_LINES]) {
  FaustusAmount grows = is_claim ? interest : -interest;

  if (interest <= 0) {
    return FF_AMOUNT_ZERO;
  }

  out_lines[0] = f_debt_line(*debt, currency, grows);
  out_lines[1] = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), category, currency, -grows);

  return FF_NONE;
}

FaustusFault faustus_debt_lines(const FaustusDebtEvent *event, const FaustusChart *chart, FaustusLine out_lines[FAUSTUS_DEBT_LINES],
                                uint32 *out_count) {
  /* What is owed shows on the debt's account below zero, or above for a claim. */
  FaustusAmount         owed      = event->is_claim ? event->amount : -event->amount;
  NexusUUID             none      = nexus_identity_uuid_nil();
  const FaustusAccount *money     = NULL;
  boolean               is_moving = event->kind == FDV_ADVANCE || event->kind == FDV_PAYMENT;
  NexusUUID             holder;
  uint32                index;

  NEXUS_PROGRAM_PRECONDITION_ALWAYS(event->kind < FDV_COUNT, "faustus: not a debt event");

  if (event->amount == 0 || (event->kind != FDV_CHARGE && event->amount < 0) || event->interest < 0) {
    return FF_AMOUNT_ZERO;
  }

  if (event->interest > event->amount && event->kind == FDV_PAYMENT) {
    return FF_DEBT_OVERPAID;
  }

  for (index = 0u; is_moving && index < chart->account_count; index++) {
    if (nexus_uint128_compare(chart->accounts[index].id, event->account) && chart->accounts[index].kind == FAK_MONEY) {
      money = &chart->accounts[index];
    }
  }

  if (is_moving && money == NULL) {
    return FF_ACCOUNT_UNKNOWN;
  }

  holder     = nexus_identity_uuid_is_nil(event->virtual_account) ? faustus_ledger_unassigned_id() : event->virtual_account;
  holder     = money != NULL && money->counted ? holder : none;
  *out_count = 2u;

  switch (event->kind) {
  case FDV_OPENING:
    out_lines[0] = f_debt_line(event->debt, event->currency, owed);
    out_lines[1] = faustus_ledger_line_other(FAK_OPENING, none, none, event->currency, -owed);
    break;

  case FDV_ADVANCE:
    out_lines[0] = faustus_ledger_line_money(event->account, holder, event->currency, -owed, event->day);
    out_lines[1] = f_debt_line(event->debt, event->currency, owed);
    break;

  case FDV_PAYMENT:
    out_lines[0] = faustus_ledger_line_money(event->account, holder, event->currency, owed, event->day);
    out_lines[1] = f_debt_line(event->debt, event->currency, -owed);

    if (event->interest > 0) {
      *out_count = FAUSTUS_DEBT_LINES;

      return faustus_debt_interest_lines(&event->debt, event->is_claim, event->category, event->currency, event->interest, &out_lines[2]);
    }

    break;

  case FDV_CHARGE:
    out_lines[0] = f_debt_line(event->debt, event->currency, owed);
    out_lines[1] = faustus_ledger_line_other(FAK_OUTSIDE, none, event->category, event->currency, -owed);
    break;

  case FDV_WRITE_OFF:
  case FDV_COUNT:
  default:
    out_lines[0] = f_debt_line(event->debt, event->currency, -owed);
    out_lines[1] = faustus_ledger_line_other(FAK_WRITE_OFF, none, none, event->currency, owed);
    break;
  }

  return FF_NONE;
}
