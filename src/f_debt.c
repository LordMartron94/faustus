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

/* The interest of an amount over days at a yearly rate. */
static FaustusFault f_debt_interest_of(FaustusAmount owed, uint32 rate_millionths, int64 days, FaustusAmount *out_interest) {
  NexusInt128 scaled = nexus_int128_from_int64(0);
  boolean     is_exact;

  is_exact = nexus_int128_multiply(nexus_int128_from_int64(owed), nexus_int128_from_int64((int64)rate_millionths), &scaled) &&
             nexus_int128_multiply(scaled, nexus_int128_from_int64(days), &scaled);

  if (!is_exact) {
    return FF_OVERFLOW;
  }

  return f_money_quotient_round(scaled, nexus_int128_from_int64((int64)FAUSTUS_DEBT_MILLIONTHS * FAUSTUS_DEBT_YEAR_DAYS), out_interest);
}

/* Adds the interest up to a day to what is owed. */
static FaustusFault f_debt_accrue(FaustusDebtState *state, FaustusDay day) {
  const FaustusDebtTerms *terms    = f_debt_terms_at(state->terms, state->term_count, day);
  FaustusAmount           interest = 0;
  FaustusFault            fault;

  if (terms == NULL || day <= state->accrued) {
    state->accrued = day > state->accrued ? day : state->accrued;

    return FF_NONE;
  }

  fault = f_debt_interest_of(state->owed, terms->rate_millionths, day - state->accrued, &interest);

  if (fault != FF_NONE || interest > INT64_MAX_VAL - state->owed || interest > INT64_MAX_VAL - state->interest) {
    return FF_OVERFLOW;
  }

  state->owed += interest;
  state->interest += interest;
  state->accrued = day;

  return FF_NONE;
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

  if (terms == NULL || terms->pause || !f_debt_is_due(&terms->rhythm, day)) {
    return 0;
  }

  return state->lowered > 0 ? state->lowered : terms->payment;
}

static FaustusFault f_debt_end_find(const FaustusDebtState *start, FaustusDay today, FaustusDay day, FaustusDay *out_free_on);

/*
The payment that, after `day`, repays what is owed by `by`, found by halving;
*out_payment is 0 when none does.
*/
static FaustusFault f_debt_payment_find(const FaustusDebtState *start, FaustusDay day, FaustusDay by, FaustusAmount *out_payment) {
  FaustusDebtState trial = *start;
  FaustusAmount    low   = 1;
  FaustusAmount    high  = start->owed;
  FaustusFault     fault = FF_NONE;
  FaustusDay       free_on;
  uint32           step;

  *out_payment = 0;

  /* A payment of all that is owed and its interest to the end is enough if any is. */
  for (step = 0u; step < 8u; step++) {
    trial.lowered = high;
    fault         = f_debt_end_find(&trial, day, by, &free_on);

    if (fault != FF_NONE) {
      return fault;
    }

    if (free_on != FAUSTUS_DAY_NONE) {
      break;
    }

    if (step == 7u || high > INT64_MAX_VAL / 2) {
      return FF_NONE;
    }

    high *= 2;
  }

  for (;;) {
    FaustusAmount middle = low + ((high - low) / 2);

    if (low >= high) {
      break;
    }

    trial.lowered = middle;
    fault         = f_debt_end_find(&trial, day, by, &free_on);

    if (fault != FF_NONE) {
      return fault;
    }

    if (free_on != FAUSTUS_DAY_NONE) {
      high = middle;
    } else {
      low = middle + 1;
    }
  }

  *out_payment = high;

  return FF_NONE;
}

/* Runs the required payments alone from the day after `today` until `day`; FAUSTUS_DAY_NONE when it is still owed then. */
static FaustusFault f_debt_end_find(const FaustusDebtState *start, FaustusDay today, FaustusDay day, FaustusDay *out_free_on) {
  FaustusDebtState state = *start;
  FaustusDay       at;

  *out_free_on = FAUSTUS_DAY_NONE;

  for (at = today + 1; at <= day; at++) {
    FaustusAmount required = f_debt_required(&state, at);
    FaustusFault  fault;

    if (required == 0) {
      continue;
    }

    fault = f_debt_accrue(&state, at);

    if (fault != FF_NONE) {
      return fault;
    }

    (void)f_debt_pay(&state, required, at);

    if (state.owed == 0) {
      *out_free_on = at;
      break;
    }
  }

  return FF_NONE;
}

/* Extra money paid on a day, lowering the later payments where the terms say so. */
static FaustusFault f_debt_extra_pay(FaustusDebtState *state, FaustusAmount amount, FaustusDay day, FaustusAmount *out_left) {
  const FaustusDebtTerms *terms = f_debt_terms_at(state->terms, state->term_count, day);
  FaustusDay              end   = FAUSTUS_DAY_NONE;
  FaustusFault            fault = f_debt_accrue(state, day);

  if (fault == FF_NONE && terms != NULL && terms->extra_lowers_payment) {
    fault = f_debt_end_find(state, day, day + FAUSTUS_DEBT_HORIZON, &end);
  }

  if (fault != FF_NONE) {
    return fault;
  }

  *out_left = f_debt_pay(state, amount, day);

  if (end != FAUSTUS_DAY_NONE && state->owed > 0) {
    FaustusAmount payment = 0;

    fault          = f_debt_payment_find(state, day, end, &payment);
    state->lowered = payment > 0 ? payment : state->lowered;
  }

  return fault;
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
  FaustusFault     fault = FF_NONE;
  FaustusDay       day;

  NEXUS_PROGRAM_PRECONDITION_ALWAYS(terms != NULL && term_count > 0u, "faustus: a debt without terms");
  NEXUS_PROGRAM_PRECONDITION_ALWAYS(owed > 0, "faustus: nothing is owed");

  f_debt_state_start(&state, terms, term_count, terms[0].debt, owed, today);

  for (day = today + 1; fault == FF_NONE && state.owed > 0 && day <= today + FAUSTUS_DEBT_HORIZON; day++) {
    FaustusAmount required = f_debt_required(&state, day);
    uint32        index;

    if (required > 0) {
      fault = f_debt_accrue(&state, day);

      if (fault == FF_NONE) {
        (void)f_debt_pay(&state, required, day);
      }
    }

    for (index = 0u; fault == FF_NONE && state.owed > 0 && index < extra_count; index++) {
      FaustusAmount left = 0;

      if (nexus_uint128_compare(extras[index].debt, state.debt) && f_debt_is_due(&extras[index].rhythm, day)) {
        fault = f_debt_extra_pay(&state, extras[index].amount, day, &left);
      }
    }
  }

  out_outlook->free_on  = state.free_on;
  out_outlook->interest = state.interest;

  return fault;
}

FaustusFault faustus_debt_payment_by(const FaustusDebtTerms *terms, uint32 term_count, FaustusAmount owed, FaustusDay today, FaustusDay by,
                                     FaustusAmount *out_payment) {
  FaustusDebtState state;
  FaustusFault     fault;

  NEXUS_PROGRAM_PRECONDITION_ALWAYS(terms != NULL && term_count > 0u, "faustus: a debt without terms");
  NEXUS_PROGRAM_PRECONDITION_ALWAYS(owed > 0, "faustus: nothing is owed");

  f_debt_state_start(&state, terms, term_count, terms[0].debt, owed, today);

  if (by > today + FAUSTUS_DEBT_HORIZON) {
    by = today + FAUSTUS_DEBT_HORIZON;
  }

  fault = f_debt_payment_find(&state, today, by, out_payment);

  return fault == FF_NONE && *out_payment == 0 ? FF_DEBT_UNPAYABLE : fault;
}

FaustusFault faustus_debt_split(const FaustusDebtTerms *terms, uint32 term_count, FaustusAmount owed, FaustusDay last_paid, FaustusDay paid,
                                FaustusAmount payment, FaustusAmount *out_interest, FaustusAmount *out_repaid) {
  const FaustusDebtTerms *in_force = f_debt_terms_at(terms, term_count, paid);
  FaustusAmount           interest = 0;
  FaustusFault            fault    = FF_NONE;

  if (in_force != NULL && owed > 0 && paid > last_paid) {
    fault = f_debt_interest_of(owed, in_force->rate_millionths, paid - last_paid, &interest);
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
        fault = f_debt_accrue(&states[index], day);

        if (fault == FF_NONE) {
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
        FaustusAmount     over  = 0;

        if (state->owed == 0 || share == 0) {
          continue;
        }

        fault = f_debt_extra_pay(state, share, day, &over);
        left -= share - over;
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
