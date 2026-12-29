/*
Schedules: the payments something that repeats is expected to make, and what
settles them. Its days are the rhythm's (f_period.c).
*/
#include <nexus.h>

#include <faustus.h>

#include "./f_internal.h"

/* TRUE when the rhythm names the day and the schedule's end and count allow it. */
static boolean f_schedule_names(const FaustusSchedule *schedule, FaustusDay due) {
  int64      number;
  FaustusDay found;

  if (schedule->end != FAUSTUS_DAY_NONE && due > schedule->end) {
    return FALSE;
  }

  return f_period_number(&schedule->rhythm, due, &number) && number >= 0 && (schedule->count == 0u || number < (int64)schedule->count) &&
         f_period_occurrence(&schedule->rhythm, number, &found) && found == due;
}

static FaustusDay f_schedule_shift(FaustusWeekendShift shift, FaustusDay due) {
  NexusDateTime date;
  NexusWeekday  weekday;
  boolean       is_date = nexus_time_date_from_days(due, &date);

  NEXUS_PROGRAM_INVARIANT(is_date, "faustus: a due day outside the calendar");
  weekday = nexus_time_date_weekday(date);

  if (shift == FWS_BEFORE && weekday == NWD_SATURDAY) {
    return due - 1;
  }

  if (shift == FWS_BEFORE && weekday == NWD_SUNDAY) {
    return due - 2;
  }

  if (shift == FWS_AFTER && weekday == NWD_SATURDAY) {
    return due + 2;
  }

  return shift == FWS_AFTER && weekday == NWD_SUNDAY ? due + 1 : due;
}

/* The amount in force on a day. */
static FaustusAmount f_schedule_price(const FaustusCommitment *commitment, FaustusDay day) {
  FaustusAmount amount = commitment->schedule->amount;
  FaustusDay    since  = FAUSTUS_DAY_NONE;
  uint32        index;

  for (index = 0u; index < commitment->price_count; index++) {
    const FaustusPrice *price = &commitment->prices[index];

    if (price->from <= day && price->from >= since) {
      amount = price->amount;
      since  = price->from;
    }
  }

  return amount;
}

/* The occurrence due on a day as it stands: what is kept of it over what the schedule says. */
static FaustusExpected f_schedule_occurrence(const FaustusCommitment *commitment, FaustusDay due) {
  FaustusExpected expected;
  uint32          index;

  expected.schedule = commitment->schedule->id;
  expected.due      = due;
  expected.day      = FAUSTUS_DAY_NONE;
  expected.amount   = 0;
  expected.settled  = 0;
  expected.skipped  = FALSE;
  expected.closed   = FALSE;

  for (index = 0u; index < commitment->kept_count; index++) {
    if (commitment->kept[index].due == due) {
      expected          = commitment->kept[index];
      expected.schedule = commitment->schedule->id;

      break;
    }
  }

  if (expected.day == FAUSTUS_DAY_NONE) {
    expected.day = f_schedule_shift(commitment->schedule->shift, due);
  }

  if (expected.amount == 0) {
    expected.amount = f_schedule_price(commitment, due);
  }

  return expected;
}

/* Puts an occurrence among `count` others, which stay the earliest first. */
static void f_schedule_insert(FaustusExpected *list, uint32 count, const FaustusExpected *expected) {
  uint32 at;

  for (at = count; at > 0u; at--) {
    if (list[at - 1u].due <= expected->due) {
      break;
    }

    list[at] = list[at - 1u];
  }

  list[at] = *expected;
}

/*
The occurrences the rhythm names within from..through, and then the kept ones it
does not name; written only when `list` is given. Returns how many there are.
*/
static uint32 f_schedule_collect(const FaustusCommitment *commitment, FaustusDay from, FaustusDay through, FaustusExpected *list) {
  const FaustusSchedule *schedule = commitment->schedule;
  FaustusDay             due      = 0;
  int64                  number   = 0;
  uint32                 count    = 0u;
  uint32                 index;

  if (f_period_number(&schedule->rhythm, from - 1, &number)) {
    number = number < 0 ? 0 : number + 1;

    for (;; number++) {
      if (!f_period_occurrence(&schedule->rhythm, number, &due) || due > through || (schedule->end != FAUSTUS_DAY_NONE && due > schedule->end) ||
          (schedule->count != 0u && number >= (int64)schedule->count)) {
        break;
      }

      /* A month's last day may be before the start it is counted from. */
      if (due < from) {
        continue;
      }

      if (list != NULL) {
        list[count] = f_schedule_occurrence(commitment, due);
      }

      count++;
    }
  }

  for (index = 0u; index < commitment->kept_count; index++) {
    due = commitment->kept[index].due;

    if (due < from || due > through || f_schedule_names(schedule, due)) {
      continue;
    }

    if (list != NULL) {
      FaustusExpected expected = f_schedule_occurrence(commitment, due);

      f_schedule_insert(list, count, &expected);
    }

    count++;
  }

  return count;
}

FaustusFault faustus_schedule_check(const FaustusSchedule *schedule) {
  NexusDateTime date;

  if (schedule->rhythm.every == 0u || schedule->rhythm.unit >= FRU_COUNT || !nexus_time_date_from_days(schedule->rhythm.start, &date) ||
      (schedule->end != FAUSTUS_DAY_NONE && schedule->end != FAUSTUS_DAY_NEVER && schedule->end < schedule->rhythm.start)) {
    return FF_RHYTHM_INVALID;
  }

  if (schedule->amount <= 0) {
    return FF_AMOUNT_ZERO;
  }

  if (!nexus_identity_uuid_is_nil(schedule->to_account) &&
      ((schedule->income && !schedule->repays) || nexus_uint128_compare(schedule->account, schedule->to_account))) {
    return FF_SAME_PLACE;
  }

  return FF_NONE;
}

FaustusFault faustus_schedule_expected(const FaustusCommitment *commitment, FaustusDay from, FaustusDay through, FaustusExpected *out_expected,
                                       uint32 capacity, uint32 *out_count) {
  FaustusFault  fault = faustus_schedule_check(commitment->schedule);
  NexusDateTime date;
  uint32        count;

  if (fault != FF_NONE) {
    return fault;
  }

  if (!nexus_time_date_from_days(from, &date) || !nexus_time_date_from_days(through, &date)) {
    return FF_OVERFLOW;
  }

  count      = f_schedule_collect(commitment, from, through, NULL);
  *out_count = count;

  if (count > capacity) {
    return FF_CAPACITY;
  }

  (void)f_schedule_collect(commitment, from, through, out_expected);

  return FF_NONE;
}

FaustusFault faustus_schedule_lines(const FaustusSchedule *schedule, const FaustusChart *chart, FaustusAmount amount, FaustusDay day,
                                    FaustusLine out_lines[FAUSTUS_SCHEDULE_LINES]) {
  const FaustusAccount *account     = f_ledger_account_find(chart, schedule->account);
  const FaustusAccount *receiver    = NULL;
  boolean               is_transfer = !nexus_identity_uuid_is_nil(schedule->to_account);
  NexusUUID             none        = nexus_identity_uuid_nil();
  NexusUUID             holder;
  FaustusAmount         change;

  NEXUS_PROGRAM_PRECONDITION(amount > 0, "faustus: nothing is paid");

  if (is_transfer) {
    receiver = f_ledger_account_find(chart, schedule->to_account);
  }

  if (account == NULL || (is_transfer && receiver == NULL)) {
    return FF_ACCOUNT_UNKNOWN;
  }

  holder = nexus_identity_uuid_is_nil(schedule->virtual_account) ? faustus_ledger_unassigned_id() : schedule->virtual_account;
  change = schedule->income ? amount : -amount;

  out_lines[0] = faustus_ledger_line_money(schedule->account, account->counted ? holder : none, schedule->currency, change, day);

  if (is_transfer && schedule->repays) {
    /* Repaying a debt raises its account towards zero; a claim paid back comes down to it. */
    out_lines[1] = faustus_ledger_line_other(FAK_DEBT, schedule->to_account, none, schedule->currency, schedule->income ? -amount : amount);
  } else if (is_transfer) {
    out_lines[1] = faustus_ledger_line_money(schedule->to_account, receiver->counted ? holder : none, schedule->currency, amount, day);
  } else {
    out_lines[1] = faustus_ledger_line_other(FAK_OUTSIDE, none, schedule->category, schedule->currency, -change);
  }

  return FF_NONE;
}

FaustusAmount faustus_schedule_paid(const FaustusSchedule *schedule, const FaustusTransaction *transaction) {
  boolean       is_transfer = !nexus_identity_uuid_is_nil(schedule->to_account);
  FaustusAmount paid        = 0;
  FaustusAmount received    = 0;
  uint32        index;

  if ((transaction->flags & FAUSTUS_TRANSACTION_VOID) != 0u) {
    return 0;
  }

  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine *line = &transaction->lines[index];
    FaustusAmount      amount;

    /* A debt's interest is a line of its own, against the debt: only what repays it counts as received. */
    if (schedule->repays && line->account_kind == FAK_DEBT && line->currency == schedule->currency &&
        nexus_uint128_compare(line->account, schedule->to_account)) {
      FaustusAmount repaid = schedule->income ? -line->amount : line->amount;

      received += repaid > 0 ? repaid : 0;
    }

    if (line->account_kind != FAK_MONEY) {
      continue;
    }

    /* A line of another currency pays what its bill said, when that is the schedule's currency. */
    if (line->currency == schedule->currency) {
      amount = line->amount;
    } else if (line->billed_currency == schedule->currency) {
      amount = line->billed_amount;
    } else {
      continue;
    }

    /* The ledger's amounts fit 64 bits added up per account (faustus_ledger_transaction_check). */
    if (nexus_uint128_compare(line->account, schedule->account)) {
      paid += schedule->income ? amount : -amount;
    } else if (is_transfer && nexus_uint128_compare(line->account, schedule->to_account)) {
      received += amount;
    }
  }

  if (paid <= 0 || (is_transfer && received <= 0)) {
    return 0;
  }

  return paid;
}

FaustusFault faustus_schedule_settle_check(const FaustusSchedule *schedule, const FaustusExpected *expected, const FaustusTransaction *transaction,
                                           FaustusAmount linked, FaustusAmount amount) {
  FaustusAmount paid = faustus_schedule_paid(schedule, transaction);

  NEXUS_PROGRAM_PRECONDITION(amount > 0 && linked >= 0, "faustus: nothing is settled");

  if (faustus_schedule_lacking(expected) == 0) {
    return FF_NOT_OPEN;
  }

  if (paid == 0) {
    return FF_SETTLE_UNFIT;
  }

  return linked > paid || amount > paid - linked ? FF_SETTLE_OVER : FF_NONE;
}

boolean faustus_schedule_match(const FaustusSchedule *schedule, const FaustusExpected *expected, const FaustusTransaction *transaction) {
  FaustusAmount paid          = faustus_schedule_paid(schedule, transaction);
  FaustusAmount lacking       = faustus_schedule_lacking(expected);
  FaustusAmount apart         = paid > lacking ? paid - lacking : lacking - paid;
  boolean       has_parties   = !nexus_identity_uuid_is_nil(schedule->party) && !nexus_identity_uuid_is_nil(transaction->party);
  boolean       is_same_party = has_parties && nexus_uint128_compare(schedule->party, transaction->party);
  boolean       is_near_in_time =
      transaction->day >= expected->day - FAUSTUS_SCHEDULE_MATCH_DAYS && transaction->day <= expected->day + FAUSTUS_SCHEDULE_MATCH_DAYS;
  boolean is_near_in_amount;

  if (paid == 0 || lacking == 0 || !is_near_in_time || (has_parties && !is_same_party)) {
    return FALSE;
  }

  is_near_in_amount = apart == 0 || ((schedule->estimated || is_same_party) && apart <= lacking / FAUSTUS_SCHEDULE_MATCH_PART);

  return is_near_in_amount;
}

/* Room past a period for the next occurrence of a schedule. */
#define FAUSTUS_SCHEDULE_SPARE 31

/* What of an occurrence was paid before the period, and what in it or later. */
static void f_schedule_payments_split(const FaustusPayment *payments, uint32 count, const FaustusExpected *expected, FaustusPeriod period,
                                      FaustusAmount *out_within, FaustusAmount *out_later) {
  uint32 index;

  *out_within = 0;
  *out_later  = 0;

  for (index = 0u; index < count; index++) {
    const FaustusPayment *payment = &payments[index];

    if (payment->due != expected->due || !nexus_uint128_compare(payment->schedule, expected->schedule) || payment->day < period.first) {
      continue;
    }

    if (payment->day > period.last) {
      *out_later += payment->amount;
    } else {
      *out_within += payment->amount;
    }
  }
}

static void f_schedule_bill_put(FaustusBill *out_bills, uint32 capacity, uint32 *count, const FaustusBill *bill) {
  if (*count < capacity) {
    out_bills[*count] = *bill;
  }

  (*count)++;
}

FaustusFault faustus_schedule_expected_list(NexusDataArena *arena, const FaustusCommitment *commitment, FaustusDay from, FaustusDay through,
                                            boolean with_overdue, FaustusExpected **out_expected, uint32 *out_count) {
  FaustusExpected *list;
  FaustusFault     fault;
  uint32           found = 0u;
  uint32           index;

  *out_expected = NULL;
  *out_count    = 0u;
  fault         = faustus_schedule_expected(commitment, from, through, NULL, 0u, &found);

  if (fault != FF_CAPACITY && fault != FF_NONE) {
    return fault;
  }

  list  = (FaustusExpected *)nexus_data_arena_allocate(arena, ((uint_large)found + commitment->kept_count + 1u) * NEXUS_SIZEOF(*list));
  fault = faustus_schedule_expected(commitment, from, through, list, found, &found);

  /* What was expected before the schedule's days changed keeps its place, though the rhythm is not followed from before since. */
  for (index = 0u; with_overdue && fault == FF_NONE && index < commitment->kept_count; index++) {
    if (commitment->kept[index].due < commitment->since) {
      FaustusExpected expected = f_schedule_occurrence(commitment, commitment->kept[index].due);

      f_schedule_insert(list, found, &expected);
      found++;
    }
  }

  *out_expected = list;
  *out_count    = found;

  return fault;
}

FaustusFault faustus_schedule_bills(const FaustusCommitment *commitments, uint32 commitment_count, const FaustusPayment *payments,
                                    uint32 payment_count, const FaustusPeriodRule *rules, uint32 rule_count, FaustusPeriod period,
                                    FaustusBill *out_bills, uint32 capacity, uint32 *out_count) {
  static const FaustusRhythm month = {0, 1u, FRU_MONTHS};
  NexusDataArena             arena;
  FaustusFault               fault = FF_NONE;
  uint32                     count = 0u;
  uint32                     at;

  NEXUS_PROGRAM_PRECONDITION(rule_count > 0u, "faustus: no period rule");
  nexus_data_arena_initialize(&arena);

  for (at = 0u; fault == FF_NONE && at < commitment_count; at++) {
    const FaustusCommitment *commitment = &commitments[at];
    const FaustusSchedule   *schedule   = commitment->schedule;
    FaustusExpected         *expected;
    FaustusBill              bill;

    FaustusDay through;
    boolean    is_billed = FALSE;
    boolean    is_longer;
    uint32     found = 0u;
    uint32     index;

    if (!f_schedule_spends(schedule)) {
      continue;
    }

    fault = faustus_schedule_check(schedule);

    if (fault != FF_NONE) {
      break;
    }

    bill.virtual_account = schedule->virtual_account;

    through = period.last + ((int64)schedule->rhythm.every * f_period_unit_days(schedule->rhythm.unit)) + FAUSTUS_SCHEDULE_SPARE;
    fault   = faustus_schedule_expected_list(&arena, commitment, commitment->since, through, TRUE, &expected, &found);

    /* What was paid this period, or is due by its end. */
    for (index = 0u; fault == FF_NONE && index < found; index++) {
      const FaustusExpected *each   = &expected[index];
      FaustusAmount          within = 0;
      FaustusAmount          later  = 0;
      FaustusAmount          amount;

      f_schedule_payments_split(payments, payment_count, each, period, &within, &later);
      amount = each->day <= period.last ? within + later + faustus_schedule_lacking(each) : within;

      if (amount > 0) {
        bill.amount  = amount;
        bill.due     = each->day;
        bill.periods = 1u;
        f_schedule_bill_put(out_bills, capacity, &count, &bill);
        is_billed = TRUE;
      }
    }

    /* A bill due monthly or more often is asked in full, however short the budget's periods. */
    is_longer = f_period_is_longer(&schedule->rhythm, &rules[rule_count - 1u].rhythm) && f_period_is_longer(&schedule->rhythm, &month);

    /* A rarer one saves for its next occurrence in the periods that have none of it. */
    for (index = 0u; fault == FF_NONE && is_longer && !is_billed && index < found; index++) {
      const FaustusExpected *each    = &expected[index];
      uint32                 periods = 1u;

      if (each->day <= period.last || faustus_schedule_lacking(each) == 0) {
        continue;
      }

      fault        = faustus_period_until(rules, rule_count, period, each->day, &periods);
      bill.amount  = faustus_schedule_lacking(each);
      bill.due     = each->day;
      bill.periods = periods;
      f_schedule_bill_put(out_bills, capacity, &count, &bill);
      is_billed = TRUE;
    }
  }

  nexus_data_arena_release(&arena);

  if (fault != FF_NONE) {
    return fault;
  }

  *out_count = count;

  return count > capacity ? FF_CAPACITY : FF_NONE;
}
