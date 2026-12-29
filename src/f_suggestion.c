/*
What is suggested to the owner; nothing is changed by itself.
*/
#include <nexus.h>

#include <faustus.h>

#include "./f_internal.h"

/* As many periods as faustus_period_until counts. */
#define FAUSTUS_SUGGESTION_PERIODS 1200

FaustusAmount faustus_suggestion_buffer_size(FaustusAmount monthly_income, FaustusAmount worst_year_unexpected) {
  if (monthly_income <= 0) {
    return 0;
  }

  return worst_year_unexpected > monthly_income ? worst_year_unexpected : monthly_income;
}

FaustusFault faustus_suggestion_buffer_fill(const FaustusPeriodRule *rules, uint32 rule_count, FaustusDay today, FaustusAmount lacking,
                                            FaustusAmount each, uint32 *out_periods, FaustusDay *out_by) {
  FaustusPeriod period;
  FaustusDay    day = today;
  FaustusDay    by  = FAUSTUS_DAY_NONE;
  FaustusAmount periods;
  FaustusAmount index;
  FaustusFault  fault;

  NEXUS_PROGRAM_PRECONDITION(each > 0, "faustus: what is added per period is above zero");

  periods = lacking > 0 ? ((lacking - 1) / each) + 1 : 0;

  if (periods > FAUSTUS_SUGGESTION_PERIODS) {
    return FF_OVERFLOW;
  }

  for (index = 0; index < periods; index++) {
    fault = faustus_period_containing(rules, rule_count, day, &period);

    if (fault != FF_NONE) {
      return fault;
    }

    by  = period.last;
    day = period.last + 1;
  }

  *out_periods = (uint32)periods;
  *out_by      = by;

  return FF_NONE;
}

/* Where the suggestions of one call go. */
typedef struct FaustusSuggestionList {
  FaustusSuggestion *out;
  uint32             capacity;
  uint32             count; /* all of them, past the capacity too */
} FaustusSuggestionList;

static FaustusSuggestionList f_suggestion_list(FaustusSuggestion *out_suggestions, uint32 capacity) {
  FaustusSuggestionList list;

  list.out      = out_suggestions;
  list.capacity = capacity;
  list.count    = 0u;

  return list;
}

/* What a call returns: what went wrong, or else whether all of it fit. */
static FaustusFault f_suggestion_done(const FaustusSuggestionList *list, FaustusFault fault) {
  if (fault != FF_NONE) {
    return fault;
  }

  return list->count > list->capacity ? FF_CAPACITY : FF_NONE;
}

static void f_suggestion_add(FaustusSuggestionList *list, FaustusSuggestionKind kind, NexusUUID subject, NexusUUID other, FaustusAmount amount,
                             uint64 state) {
  if (list->count < list->capacity) {
    FaustusSuggestion *suggestion = &list->out[list->count];

    nexus_memory_object_clear(*suggestion);
    suggestion->kind    = kind;
    suggestion->subject = subject;
    suggestion->other   = other;
    suggestion->amount  = amount;
    suggestion->state   = state;
  }

  list->count++;
}

/* Whether money of the account is for bills or for a target with a date. */
static boolean f_suggestion_is_spoken_for(const FaustusSuggestionBooks *books, NexusUUID virtual_account) {
  const FaustusTarget *target = f_waterfall_target_find(books->rules, virtual_account);
  uint32               index;

  if (target != NULL && target->by != FAUSTUS_DAY_NONE) {
    return TRUE;
  }

  for (index = 0u; index < books->rules->bucket_count; index++) {
    const FaustusBucket *bucket = &books->rules->buckets[index];

    if ((bucket->kind == FBK_BILLS || bucket->kind == FBK_BY_DATE) && nexus_uint128_compare(bucket->virtual_account, virtual_account)) {
      return TRUE;
    }
  }

  for (index = 0u; index < books->figures->bill_count; index++) {
    if (nexus_uint128_compare(books->figures->bills[index].virtual_account, virtual_account)) {
      return TRUE;
    }
  }

  for (index = 0u; index < books->commitment_count; index++) {
    const FaustusSchedule *schedule = books->commitments[index].schedule;

    if (!schedule->income && nexus_uint128_compare(schedule->virtual_account, virtual_account)) {
      return TRUE;
    }
  }

  return FALSE;
}

/* What is overdue of the bills that a virtual account pays. */
static FaustusFault f_suggestion_overdue(NexusDataArena *arena, const FaustusSuggestionBooks *books, NexusUUID virtual_account,
                                         FaustusAmount *out_amount) {
  uint32 index;

  *out_amount = 0;

  for (index = 0u; index < books->commitment_count; index++) {
    const FaustusCommitment *commitment = &books->commitments[index];
    const FaustusSchedule   *schedule   = commitment->schedule;
    FaustusExpected         *expected   = NULL;
    FaustusFault             fault;
    uint32                   found = 0u;
    uint32                   each;

    if (!f_schedule_spends(schedule) || !nexus_uint128_compare(schedule->virtual_account, virtual_account)) {
      continue;
    }

    fault = faustus_schedule_expected_list(arena, commitment, commitment->since, books->today - 1, TRUE, &expected, &found);

    if (fault != FF_NONE) {
      return fault;
    }

    for (each = 0u; each < found; each++) {
      *out_amount += expected[each].day < books->today ? faustus_schedule_lacking(&expected[each]) : 0;
    }
  }

  return FF_NONE;
}

/* The order in which the sources of a cover are tried. */
typedef enum FaustusSuggestionSource {
  FSS_BUFFER,
  FSS_RETURNING,
  FSS_UNTARGETED,

  FSS_COUNT
} FaustusSuggestionSource;

/* Whether the account is a source of that class. */
static boolean f_suggestion_is_source(const FaustusSuggestionBooks *books, NexusUUID virtual_account, FaustusSuggestionSource source) {
  boolean is_buffer = nexus_uint128_compare(virtual_account, books->buffer);
  boolean is_returning;

  if (source == FSS_BUFFER) {
    return is_buffer;
  }

  /* Unassigned is offered ahead of the sources, less what waits for the division. */
  if (is_buffer || nexus_uint128_compare(virtual_account, faustus_ledger_unassigned_id()) || f_suggestion_is_spoken_for(books, virtual_account)) {
    return FALSE;
  }

  is_returning = faustus_waterfall_leftover(books->rules, virtual_account, NULL) == FL_RETURN;

  return source == FSS_RETURNING ? is_returning : !is_returning && f_waterfall_target_find(books->rules, virtual_account) == NULL;
}

/* The virtual accounts of the chart, in the order of their IDs, with what each still has to give. */
typedef struct FaustusSuggestionAccount {
  NexusUUID     id;
  FaustusAmount held;
  boolean       closed;
} FaustusSuggestionAccount;

static FaustusSuggestionAccount *f_suggestion_accounts(NexusDataArena *arena, const FaustusSuggestionBooks *books) {
  uint32                    count = books->chart->virtual_account_count;
  FaustusSuggestionAccount *accounts =
      (FaustusSuggestionAccount *)nexus_data_arena_allocate(arena, ((uint_large)count + 1u) * NEXUS_SIZEOF(*accounts));
  uint32 index;

  for (index = 0u; index < count; index++) {
    const FaustusVirtualAccount *account = &books->chart->virtual_accounts[index];

    accounts[index].id     = account->id;
    accounts[index].closed = account->closed;
    accounts[index].held   = faustus_balances_virtual(books->balances, account->id, books->rules->currency);

    /* Due later is below zero by design: nothing is to cover, give or take. */
    if (nexus_uint128_compare(account->id, faustus_ledger_due_later_id())) {
      accounts[index].closed = TRUE;
      accounts[index].held   = 0;
    }
  }

  if (count > 1u) {
    NexusDataArray order = nexus_data_array_view_create(accounts, NEXUS_SIZEOF(*accounts), count);

    nexus_data_array_sort(&order, f_virtual_compare, NULL);
  }

  return accounts;
}

/* What the Buffer may still give to an account: what unexpected purchases took from it. */
static FaustusAmount f_suggestion_unexpected(const FaustusSuggestionBooks *books, NexusUUID virtual_account) {
  uint32 index;

  for (index = 0u; index < books->unexpected_count; index++) {
    if (nexus_uint128_compare(books->unexpected[index].virtual_account, virtual_account)) {
      return books->unexpected[index].amount;
    }
  }

  return 0;
}

/* Covers one overspent account from Unassigned and then the others, in the sources' order. */
static void f_suggestion_cover(FaustusSuggestionList *list, const FaustusSuggestionBooks *books, FaustusSuggestionAccount *accounts, uint32 at,
                               FaustusAmount *unassigned) {
  NexusUUID     subject = accounts[at].id;
  FaustusAmount deficit = -accounts[at].held;
  uint64        state   = faustus_suggestion_state(deficit, books->figures->period.first);
  FaustusAmount allowed = f_suggestion_unexpected(books, subject);
  uint32        source;
  uint32        index;

  if (*unassigned > 0) {
    FaustusAmount given = *unassigned < deficit ? *unassigned : deficit;

    f_suggestion_add(list, FSK_OVERSPENT, subject, faustus_ledger_unassigned_id(), given, state);
    *unassigned -= given;
    deficit -= given;
  }

  for (source = 0u; source < (uint32)FSS_COUNT; source++) {
    for (index = 0u; deficit > 0 && index < books->chart->virtual_account_count; index++) {
      FaustusSuggestionAccount *from  = &accounts[index];
      FaustusAmount             given = from->held < deficit ? from->held : deficit;

      if (index == at || from->closed || from->held <= 0 || !f_suggestion_is_source(books, from->id, (FaustusSuggestionSource)source)) {
        continue;
      }

      given = source == (uint32)FSS_BUFFER && given > allowed ? allowed : given;

      if (given <= 0) {
        continue;
      }

      f_suggestion_add(list, FSK_OVERSPENT, subject, from->id, given, state);
      from->held -= given;
      deficit -= given;
    }
  }
}

/* What of Unassigned goes to an account that lacks an amount. */
static void f_suggestion_place(FaustusSuggestionList *list, NexusUUID subject, FaustusAmount lacking, FaustusAmount *unassigned, uint64 state) {
  FaustusAmount given = *unassigned < lacking ? *unassigned : lacking;

  if (given <= 0 || nexus_uint128_compare(subject, faustus_ledger_unassigned_id())) {
    return;
  }

  f_suggestion_add(list, FSK_IDLE_MONEY, subject, faustus_ledger_unassigned_id(), given, state);
  *unassigned -= given;
}

FaustusFault faustus_suggestion_moves(const FaustusSuggestionBooks *books, FaustusSuggestion *out_suggestions, uint32 capacity, uint32 *out_count) {
  FaustusSuggestionList     list = f_suggestion_list(out_suggestions, capacity);
  FaustusSuggestionAccount *accounts;
  FaustusAmount            *placed; /* to each account for its overdue bills, by its place */
  FaustusAmount             unassigned = faustus_balances_virtual(books->balances, faustus_ledger_unassigned_id(), books->rules->currency);
  uint64                    state;
  uint32                    count = books->chart->virtual_account_count;
  uint32                    placed_before;
  NexusDataArena            arena;
  FaustusFault              fault = FF_NONE;
  uint32                    index;

  unassigned -= books->waiting > 0 ? books->waiting : 0;
  nexus_data_arena_initialize(&arena);
  accounts = f_suggestion_accounts(&arena, books);
  placed   = (FaustusAmount *)nexus_data_arena_allocate(&arena, ((uint_large)count + 1u) * NEXUS_SIZEOF(*placed));

  for (index = 0u; index < count; index++) {
    placed[index] = 0;

    if (!accounts[index].closed && accounts[index].held < 0) {
      f_suggestion_cover(&list, books, accounts, index, &unassigned);
    }
  }

  state         = faustus_suggestion_state(unassigned, 0);
  placed_before = list.count;

  /* Overdue bills, then targets with a date, then the Buffer. */
  for (index = 0u; fault == FF_NONE && index < count; index++) {
    FaustusAmount overdue = 0;
    FaustusAmount held    = accounts[index].held > 0 ? accounts[index].held : 0;
    FaustusAmount before  = unassigned;

    if (!accounts[index].closed) {
      fault = f_suggestion_overdue(&arena, books, accounts[index].id, &overdue);
    }

    if (fault == FF_NONE) {
      f_suggestion_place(&list, accounts[index].id, overdue - held, &unassigned, state);
      placed[index] = before - unassigned;
    }
  }

  for (index = 0u; fault == FF_NONE && index < count; index++) {
    const FaustusTarget *target = f_waterfall_target_find(books->rules, accounts[index].id);
    FaustusAmount        held   = accounts[index].held > 0 ? accounts[index].held : 0;

    if (target != NULL && target->by != FAUSTUS_DAY_NONE && !accounts[index].closed) {
      f_suggestion_place(&list, accounts[index].id, target->amount - held - placed[index], &unassigned, state);
    }
  }

  for (index = 0u; fault == FF_NONE && index < count; index++) {
    const FaustusTarget *target = f_waterfall_target_find(books->rules, accounts[index].id);
    FaustusAmount        held   = accounts[index].held > 0 ? accounts[index].held : 0;

    if (target != NULL && target->by == FAUSTUS_DAY_NONE && !accounts[index].closed && nexus_uint128_compare(accounts[index].id, books->buffer)) {
      f_suggestion_place(&list, accounts[index].id, target->amount - held - placed[index], &unassigned, state);
    }
  }

  if (fault == FF_NONE && unassigned > 0 && list.count == placed_before) {
    f_suggestion_add(&list, FSK_IDLE_MONEY, nexus_identity_uuid_nil(), nexus_identity_uuid_nil(), unassigned, state);
  }

  nexus_data_arena_release(&arena);
  *out_count = list.count;

  return f_suggestion_done(&list, fault);
}

/* As many periods as a repeated move is looked for over, and in how many it has to be. */
#define FAUSTUS_SUGGESTION_MOVE_PERIODS 4u
#define FAUSTUS_SUGGESTION_MOVE_TIMES   3u

/* The running period and those before it, the running one first. */
static FaustusFault f_suggestion_periods(const FaustusHistory *history, FaustusPeriod out_periods[FAUSTUS_SUGGESTION_MOVE_PERIODS]) {
  FaustusDay   day   = history->today;
  FaustusFault fault = FF_NONE;
  uint32       index;

  for (index = 0u; fault == FF_NONE && index < FAUSTUS_SUGGESTION_MOVE_PERIODS; index++) {
    fault = faustus_period_containing(history->rules, history->rule_count, day, &out_periods[index]);
    day   = out_periods[index].first - 1;
  }

  return fault;
}

/*
The amounts above zero of the periods' nets, sorted, the direction of `sign`;
how many there are.
*/
static uint32 f_suggestion_nets(const FaustusAmount nets[FAUSTUS_SUGGESTION_MOVE_PERIODS], FaustusAmount sign,
                                FaustusAmount out_amounts[FAUSTUS_SUGGESTION_MOVE_PERIODS]) {
  uint32 count = 0u;
  uint32 index;
  uint32 at;

  for (index = 0u; index < FAUSTUS_SUGGESTION_MOVE_PERIODS; index++) {
    FaustusAmount amount = nets[index] * sign;

    if (amount <= 0) {
      continue;
    }

    for (at = count; at > 0u && out_amounts[at - 1u] > amount; at--) {
      out_amounts[at] = out_amounts[at - 1u];
    }

    out_amounts[at] = amount;
    count++;
  }

  return count;
}

/* Whether two moves are between the same two accounts, whichever way. */
static boolean f_suggestion_same_two(const FaustusHistoryMove *first, const FaustusHistoryMove *second) {
  return (nexus_uint128_compare(first->from, second->from) && nexus_uint128_compare(first->into, second->into)) ||
         (nexus_uint128_compare(first->from, second->into) && nexus_uint128_compare(first->into, second->from));
}

FaustusFault faustus_suggestion_repeated_moves(const FaustusHistory *history, FaustusSuggestion *out_suggestions, uint32 capacity,
                                               uint32 *out_count) {
  FaustusSuggestionList list  = f_suggestion_list(out_suggestions, capacity);
  uint_large            count = nexus_data_list_length_get(history->moves);
  FaustusPeriod         periods[FAUSTUS_SUGGESTION_MOVE_PERIODS];
  FaustusFault          fault;
  uint_large            index;
  uint_large            other;

  fault = f_suggestion_periods(history, periods);

  if (fault != FF_NONE) {
    return fault;
  }

  for (index = 0u; index < count; index++) {
    const FaustusHistoryMove *move                                  = (const FaustusHistoryMove *)nexus_data_list_at(history->moves, index);
    FaustusAmount             nets[FAUSTUS_SUGGESTION_MOVE_PERIODS] = {0};
    FaustusAmount             amounts[FAUSTUS_SUGGESTION_MOVE_PERIODS];
    FaustusDay                latest  = move->day;
    boolean                   is_seen = FALSE;
    FaustusAmount             sign;

    /* The pair was looked at with its first move. */
    for (other = 0u; !is_seen && other < index; other++) {
      is_seen = f_suggestion_same_two(move, (const FaustusHistoryMove *)nexus_data_list_at(history->moves, other));
    }

    for (other = index; !is_seen && other < count; other++) {
      const FaustusHistoryMove *each = (const FaustusHistoryMove *)nexus_data_list_at(history->moves, other);
      uint32                    period;

      if (!f_suggestion_same_two(move, each)) {
        continue;
      }

      for (period = 0u; period < FAUSTUS_SUGGESTION_MOVE_PERIODS; period++) {
        if (each->day >= periods[period].first && each->day <= periods[period].last) {
          nets[period] += nexus_uint128_compare(each->into, move->into) ? each->amount : -each->amount;
          latest = each->day > latest ? each->day : latest;
        }
      }
    }

    for (sign = -1; !is_seen && sign <= 1; sign += 2) {
      uint32        times   = f_suggestion_nets(nets, sign, amounts);
      NexusUUID     subject = sign > 0 ? move->into : move->from;
      NexusUUID     from    = sign > 0 ? move->from : move->into;
      FaustusAmount middle;

      /* Money moved back to Unassigned again and again is nothing to budget for. */
      if (times < FAUSTUS_SUGGESTION_MOVE_TIMES || nexus_uint128_compare(subject, faustus_ledger_unassigned_id())) {
        continue;
      }

      middle = amounts[times / 2u];

      /* Of an even number, halfway between the two in the middle. */
      if (times % 2u == 0u) {
        middle = amounts[(times / 2u) - 1u] + ((middle - amounts[(times / 2u) - 1u]) / 2);
      }

      f_suggestion_add(&list, FSK_REPEATED_MOVE, subject, from, middle, faustus_suggestion_state(latest, sign));
    }
  }

  *out_count = list.count;

  return f_suggestion_done(&list, FF_NONE);
}

FaustusFault faustus_suggestion_shortfalls(const FaustusSuggestionBooks *books, const FaustusForecast *forecast, uint32 forecast_count,
                                           FaustusSuggestion *out_suggestions, uint32 capacity, uint32 *out_count) {
  FaustusSuggestionList list = f_suggestion_list(out_suggestions, capacity);
  uint32                index;
  uint32                other;

  for (index = 0u; index < forecast_count; index++) {
    NexusUUID     account = forecast[index].virtual_account;
    FaustusAmount extra   = 0;
    boolean       is_seen = FALSE;

    for (other = 0u; !is_seen && other < index; other++) {
      is_seen = nexus_uint128_compare(forecast[other].virtual_account, account);
    }

    if (is_seen || !f_suggestion_is_spoken_for(books, account)) {
      continue;
    }

    for (other = index; other < forecast_count; other++) {
      FaustusAmount periods = (FaustusAmount)forecast[other].period + 1;

      if (nexus_uint128_compare(forecast[other].virtual_account, account) && forecast[other].missing > 0) {
        FaustusAmount needed = ((forecast[other].missing - 1) / periods) + 1;

        extra = needed > extra ? needed : extra;
      }
    }

    if (extra > 0) {
      f_suggestion_add(&list, FSK_SHORTFALL, account, nexus_identity_uuid_nil(), extra, faustus_suggestion_state(extra, 0));
    }
  }

  *out_count = list.count;

  return f_suggestion_done(&list, FF_NONE);
}

/* The rate a debt's terms in force on a day ask; 0 without terms. */
static uint32 f_suggestion_rate(const FaustusDebtOwed *debt, FaustusDay day) {
  const FaustusDebtTerms *terms = f_debt_terms_at(debt->terms, debt->term_count, day);

  return terms == NULL ? 0u : terms->rate_millionths;
}

/* Whether the first debt is paid before the second: by the owner's places when any has one, else by rate. */
static boolean f_suggestion_debt_precedes(const FaustusSuggestionDebt *first, const FaustusSuggestionDebt *second, boolean is_own, FaustusDay today) {
  uint32 first_key;
  uint32 second_key;

  if (is_own) {
    first_key  = first->rank == 0u ? UINT32_MAX_VAL : first->rank;
    second_key = second->rank == 0u ? UINT32_MAX_VAL : second->rank;
  } else {
    first_key  = UINT32_MAX_VAL - f_suggestion_rate(&first->owed, today);
    second_key = UINT32_MAX_VAL - f_suggestion_rate(&second->owed, today);
  }

  return first_key != second_key ? first_key < second_key : nexus_identity_uuid_precedes(first->owed.debt, second->owed.debt);
}

/* The interest paying an amount tomorrow saves; 0 when the debt is not repaid within what can be told. */
static FaustusFault f_suggestion_saved(const FaustusDebtOwed *debt, FaustusAmount paid, FaustusDay today, FaustusAmount *out_saved) {
  FaustusDebtOutlook without;
  FaustusDebtOutlook with;
  FaustusExtra       extra;
  FaustusFault       fault;

  *out_saved = 0;

  if (debt->term_count == 0u) {
    return FF_NONE;
  }

  nexus_memory_object_clear(extra);
  extra.debt         = debt->debt;
  extra.amount       = paid;
  extra.rhythm.start = today + 1;

  fault = faustus_debt_project(debt->terms, debt->term_count, debt->owed, today, NULL, 0u, &without);

  if (fault == FF_NONE) {
    fault = faustus_debt_project(debt->terms, debt->term_count, debt->owed, today, &extra, 1u, &with);
  }

  if (fault == FF_NONE && without.free_on != FAUSTUS_DAY_NONE && with.free_on != FAUSTUS_DAY_NONE && without.interest > with.interest) {
    *out_saved = without.interest - with.interest;
  }

  return fault;
}

FaustusFault faustus_suggestion_debts(const FaustusSuggestionDebt *debts, uint32 debt_count, const FaustusBalances *balances,
                                      FaustusCurrency currency, FaustusDay today, FaustusSuggestion *out_suggestions, uint32 capacity,
                                      uint32 *out_count) {
  FaustusSuggestionList         list  = f_suggestion_list(out_suggestions, capacity);
  FaustusFault                  fault = FF_NONE;
  const FaustusSuggestionDebt **order;
  NexusDataArena                arena;
  uint32                        index;
  uint32                        other;

  nexus_data_arena_initialize(&arena);
  order = (const FaustusSuggestionDebt **)nexus_data_arena_allocate(&arena, ((uint_large)debt_count + 1u) * NEXUS_SIZEOF(*order));

  for (index = 0u; fault == FF_NONE && index < debt_count; index++) {
    NexusUUID     source = debts[index].extra_account;
    FaustusAmount money;
    uint32        count   = 0u;
    boolean       is_own  = FALSE;
    boolean       is_seen = nexus_identity_uuid_is_nil(source);

    for (other = 0u; !is_seen && other < index; other++) {
      is_seen = nexus_uint128_compare(debts[other].extra_account, source);
    }

    if (is_seen) {
      continue;
    }

    money = faustus_balances_virtual(balances, source, currency);

    for (other = index; other < debt_count; other++) {
      is_own = is_own || (nexus_uint128_compare(debts[other].extra_account, source) && debts[other].rank > 0u);
    }

    for (other = index; other < debt_count; other++) {
      uint32 at;

      if (!nexus_uint128_compare(debts[other].extra_account, source) || debts[other].owed.owed <= 0) {
        continue;
      }

      for (at = count; at > 0u && f_suggestion_debt_precedes(&debts[other], order[at - 1u], is_own, today); at--) {
        order[at] = order[at - 1u];
      }

      order[at] = &debts[other];
      count++;
    }

    /* What is overdue of any goes first; then each in turn. */
    for (other = 0u; fault == FF_NONE && money > 0 && other < count * 2u; other++) {
      const FaustusDebtOwed *debt    = &order[other % count]->owed;
      boolean                is_late = other < count;
      FaustusAmount          overdue = debt->overdue < debt->owed ? debt->overdue : debt->owed;
      FaustusAmount          lacking = is_late ? overdue : debt->owed - (overdue > 0 ? overdue : 0);
      FaustusAmount          paid    = money < lacking ? money : lacking;
      FaustusAmount          saved   = 0;

      if (paid <= 0) {
        continue;
      }

      fault = f_suggestion_saved(debt, paid, today, &saved);
      f_suggestion_add(&list, FSK_DEBT_ORDER, debt->debt, source, paid, faustus_suggestion_state(money, debt->overdue));

      if (list.count <= list.capacity) {
        list.out[list.count - 1u].gain = saved;
      }

      money -= paid;
    }
  }

  nexus_data_arena_release(&arena);
  *out_count = list.count;

  return f_suggestion_done(&list, fault);
}

/* How many payments make a spotted schedule. */
#define FAUSTUS_SUGGESTION_PAYMENTS 3u

/* The rhythms a schedule is spotted in, with the days between two payments of each. */
typedef struct FaustusSuggestionRhythm {
  FaustusRhythmUnit unit;
  uint32            every;
  int32             least;
  int32             most;
} FaustusSuggestionRhythm;

static const FaustusSuggestionRhythm f_suggestion_rhythms[] = {{FRU_WEEKS, 1u, 6, 8},      /* weekly */
                                                               {FRU_WEEKS, 2u, 13, 15},    /* every other week */
                                                               {FRU_MONTHS, 1u, 26, 35},   /* monthly */
                                                               {FRU_MONTHS, 3u, 85, 97},   /* quarterly */
                                                               {FRU_YEARS, 1u, 355, 375}}; /* yearly */

/*
Keeps the latest FAUSTUS_SUGGESTION_PAYMENTS of what is offered one by one, the
oldest first, each with its day; of equal days the later offered counts as later.
*/
static void f_suggestion_keep(const void *items[FAUSTUS_SUGGESTION_PAYMENTS], FaustusDay days[FAUSTUS_SUGGESTION_PAYMENTS], uint32 *found,
                              const void *item, FaustusDay day) {
  uint32 at;

  if (*found < FAUSTUS_SUGGESTION_PAYMENTS) {
    for (at = *found; at > 0u && days[at - 1u] > day; at--) {
      items[at] = items[at - 1u];
      days[at]  = days[at - 1u];
    }

    (*found)++;
  } else if (day >= days[0]) {
    for (at = 0u; at + 1u < FAUSTUS_SUGGESTION_PAYMENTS && days[at + 1u] <= day; at++) {
      items[at] = items[at + 1u];
      days[at]  = days[at + 1u];
    }
  } else {
    return;
  }

  items[at] = item;
  days[at]  = day;
}

/* The last three payments of the pair, the oldest first; how many there are of them. */
static uint32 f_suggestion_last(const FaustusHistory *history, const FaustusHistoryPayment *pair,
                                const FaustusHistoryPayment *out_last[FAUSTUS_SUGGESTION_PAYMENTS]) {
  uint_large  count = nexus_data_list_length_get(history->payments);
  const void *kept[FAUSTUS_SUGGESTION_PAYMENTS];
  FaustusDay  days[FAUSTUS_SUGGESTION_PAYMENTS];
  uint32      found = 0u;
  uint_large  index;
  uint32      at;

  for (index = 0u; index < count; index++) {
    const FaustusHistoryPayment *payment = (const FaustusHistoryPayment *)nexus_data_list_at(history->payments, index);

    if (nexus_uint128_compare(payment->party, pair->party) && nexus_uint128_compare(payment->account, pair->account)) {
      f_suggestion_keep(kept, days, &found, payment, payment->day);
    }
  }

  for (at = 0u; at < found; at++) {
    out_last[at] = (const FaustusHistoryPayment *)kept[at];
  }

  return found;
}

/* The middle of three. */
static FaustusAmount f_suggestion_middle(FaustusAmount first, FaustusAmount second, FaustusAmount third) {
  FaustusAmount low  = first < second ? first : second;
  FaustusAmount high = first < second ? second : first;

  if (third < low) {
    return low;
  }

  return third > high ? high : third;
}

/* The schedule three payments make, the oldest first; FALSE when they make none. */
static boolean f_suggestion_spot(const FaustusHistory *history, const FaustusHistoryPayment *const last[FAUSTUS_SUGGESTION_PAYMENTS],
                                 FaustusSchedule *out_schedule) {
  FaustusAmount middle = f_suggestion_middle(last[0]->amount, last[1]->amount, last[2]->amount);
  int64         first  = last[1]->day - last[0]->day;
  int64         second = last[2]->day - last[1]->day;
  boolean       exact  = TRUE;
  uint32        index;

  for (index = 0u; index < FAUSTUS_SUGGESTION_PAYMENTS; index++) {
    FaustusAmount off = last[index]->amount > middle ? last[index]->amount - middle : middle - last[index]->amount;

    if (off > middle / FAUSTUS_SCHEDULE_MATCH_PART) {
      return FALSE;
    }

    exact = exact && off == 0;
  }

  for (index = 0u; index < NEXUS_ARRAY_SIZE_ELEMENTS(f_suggestion_rhythms); index++) {
    const FaustusSuggestionRhythm *rhythm = &f_suggestion_rhythms[index];

    if (first < rhythm->least || first > rhythm->most || second < rhythm->least || second > rhythm->most) {
      continue;
    }

    /* A payment one and a half intervals late has stopped. */
    if (history->today - last[2]->day > rhythm->most + (rhythm->most / 2)) {
      return FALSE;
    }

    nexus_memory_object_clear(*out_schedule);
    out_schedule->rhythm.unit  = rhythm->unit;
    out_schedule->rhythm.every = rhythm->every;

    if (rhythm->unit == FRU_WEEKS) {
      out_schedule->rhythm.start = last[2]->day + (7 * (FaustusDay)rhythm->every);
    } else if (!f_period_months_on(last[2]->day, rhythm->unit == FRU_YEARS ? 12 : (int64)rhythm->every, &out_schedule->rhythm.start)) {
      return FALSE;
    }

    out_schedule->party           = last[2]->party;
    out_schedule->account         = last[2]->account;
    out_schedule->virtual_account = last[2]->virtual_account;
    out_schedule->category        = last[2]->category;
    out_schedule->currency        = history->currency;
    out_schedule->amount          = middle;
    out_schedule->estimated       = !exact;
    out_schedule->end             = FAUSTUS_DAY_NONE;

    return TRUE;
  }

  return FALSE;
}

boolean faustus_suggestion_schedule(const FaustusHistory *history, const FaustusSchedule *kept, uint32 kept_count, uint32 *cursor,
                                    FaustusSchedule *out_schedule, FaustusDay *out_last_paid) {
  uint_large count = nexus_data_list_length_get(history->payments);
  uint_large index;
  uint32     other;

  for (index = *cursor; index < count; index++) {
    const FaustusHistoryPayment *payment = (const FaustusHistoryPayment *)nexus_data_list_at(history->payments, index);
    const FaustusHistoryPayment *last[FAUSTUS_SUGGESTION_PAYMENTS];
    boolean                      is_passed = FALSE;

    /* The pair was looked at with its first payment. */
    for (other = 0u; !is_passed && other < index; other++) {
      const FaustusHistoryPayment *earlier = (const FaustusHistoryPayment *)nexus_data_list_at(history->payments, other);

      is_passed = nexus_uint128_compare(earlier->party, payment->party) && nexus_uint128_compare(earlier->account, payment->account);
    }

    for (other = 0u; !is_passed && other < kept_count; other++) {
      is_passed = nexus_uint128_compare(kept[other].party, payment->party) && nexus_uint128_compare(kept[other].account, payment->account);
    }

    if (is_passed || f_suggestion_last(history, payment, last) < FAUSTUS_SUGGESTION_PAYMENTS || !f_suggestion_spot(history, last, out_schedule)) {
      continue;
    }

    *cursor        = (uint32)index + 1u;
    *out_last_paid = last[2]->day;

    return TRUE;
  }

  *cursor = (uint32)count;

  return FALSE;
}

/* The estimate drifts when it is this part of it, or more, from what was paid. */
#define FAUSTUS_SUGGESTION_DRIFT_PART 50

/* What the forecaster makes of the settled occurrences, the oldest first; FALSE when it makes nothing. */
static boolean f_suggestion_forecast(const FaustusExpected *settled, uint32 settled_count, FaustusAmount *out_amount) {
  FaustusAmount bills[FAUSTUS_FORECAST_MOST];
  FaustusDay    days[FAUSTUS_FORECAST_MOST];
  FaustusNext   next;
  uint32        found = 0u;
  uint32        index;

  for (index = 0u; index < settled_count; index++) {
    const FaustusExpected *each    = &settled[index];
    boolean                is_bill = !each->skipped && each->settled > 0 && faustus_schedule_lacking(each) <= 0;
    uint32                 at;

    if (!is_bill || (found == FAUSTUS_FORECAST_MOST && each->due < days[0])) {
      continue;
    }

    /* A full list drops its oldest; then the bill goes in by its day. */
    if (found == FAUSTUS_FORECAST_MOST) {
      for (at = 1u; at < found; at++) {
        bills[at - 1u] = bills[at];
        days[at - 1u]  = days[at];
      }

      found--;
    }

    for (at = found; at > 0u && days[at - 1u] > each->due; at--) {
      bills[at] = bills[at - 1u];
      days[at]  = days[at - 1u];
    }

    bills[at] = each->settled;
    days[at]  = each->due;
    found++;
  }

  if (!faustus_forecast_next(bills, found, &next)) {
    return FALSE;
  }

  *out_amount = next.amount;

  return TRUE;
}

boolean faustus_suggestion_estimate(const FaustusSchedule *schedule, const FaustusExpected *settled, uint32 settled_count,
                                    FaustusAmount *out_amount) {
  const void   *last[FAUSTUS_SUGGESTION_PAYMENTS];
  FaustusDay    days[FAUSTUS_SUGGESTION_PAYMENTS];
  FaustusAmount paid[FAUSTUS_SUGGESTION_PAYMENTS];

  uint32 found = 0u;
  uint32 above = 0u;
  uint32 below = 0u;
  uint32 index;

  FaustusAmount forecast;
  FaustusAmount off;

  if (!schedule->estimated) {
    return FALSE;
  }

  /* The last three that nothing more is due of, the oldest first. */
  for (index = 0u; index < settled_count; index++) {
    const FaustusExpected *each = &settled[index];

    if (!each->skipped && each->settled > 0 && faustus_schedule_lacking(each) <= 0) {
      f_suggestion_keep(last, days, &found, each, each->due);
    }
  }

  if (found < FAUSTUS_SUGGESTION_PAYMENTS) {
    return FALSE;
  }

  for (index = 0u; index < FAUSTUS_SUGGESTION_PAYMENTS; index++) {
    paid[index] = ((const FaustusExpected *)last[index])->settled;
    above += paid[index] > schedule->amount ? 1u : 0u;
    below += paid[index] < schedule->amount ? 1u : 0u;
  }

  /* It drifted when all three are on one side of it. */
  if (above < FAUSTUS_SUGGESTION_PAYMENTS && below < FAUSTUS_SUGGESTION_PAYMENTS) {
    return FALSE;
  }

  /* The forecast is over all of them, and must still be off to the side the last three are. */
  if (!f_suggestion_forecast(settled, settled_count, &forecast)) {
    return FALSE;
  }

  off = above == 0u ? schedule->amount - forecast : forecast - schedule->amount;

  if (off <= 0 || off < schedule->amount / FAUSTUS_SUGGESTION_DRIFT_PART) {
    return FALSE;
  }

  *out_amount = forecast;

  return TRUE;
}

/*
The last layer with a bucket, which is what Free to spend is read from, or the last of all while none has one; NULL
without a layer.
*/
static const FaustusLayer *f_suggestion_layer(const FaustusRules *rules) {
  const FaustusLayer *last      = NULL;
  boolean             is_filled = FALSE;
  uint32              index;
  uint32              bucket;

  for (index = 0u; index < rules->layer_count; index++) {
    const FaustusLayer *layer     = &rules->layers[index];
    boolean             has_one   = FALSE;
    boolean             is_better = FALSE;

    for (bucket = 0u; !has_one && bucket < rules->bucket_count; bucket++) {
      has_one = nexus_uint128_compare(rules->buckets[bucket].layer, layer->id);
    }

    is_better = last == NULL || (has_one && !is_filled) || (has_one == is_filled && layer->rank > last->rank);

    if (is_better) {
      last      = layer;
      is_filled = has_one;
    }
  }

  return last;
}

/* The fixed bucket without an own period that feeds the account; NULL when there is none. */
static const FaustusBucket *f_suggestion_bucket(const FaustusRules *rules, NexusUUID virtual_account) {
  uint32 index;

  for (index = 0u; index < rules->bucket_count; index++) {
    const FaustusBucket *bucket = &rules->buckets[index];

    if (bucket->kind == FBK_FIXED && bucket->own_period.every == 0u && nexus_uint128_compare(bucket->virtual_account, virtual_account)) {
      return bucket;
    }
  }

  return NULL;
}

uint32 faustus_suggestion_buckets(const FaustusRules *rules, const FaustusSuggestion *suggestion,
                                  FaustusBucket out_buckets[FAUSTUS_SUGGESTION_BUCKETS]) {
  const FaustusBucket *raised  = f_suggestion_bucket(rules, suggestion->subject);
  const FaustusBucket *lowered = f_suggestion_bucket(rules, suggestion->other);

  if (raised != NULL) {
    out_buckets[0] = *raised;
    out_buckets[0].amount += suggestion->amount;
  } else {
    const FaustusLayer *last = f_suggestion_layer(rules);

    if (last == NULL) {
      return 0u;
    }

    nexus_memory_object_clear(out_buckets[0]);
    out_buckets[0].layer           = last->id;
    out_buckets[0].virtual_account = suggestion->subject;
    out_buckets[0].kind            = FBK_FIXED;
    out_buckets[0].amount          = suggestion->amount;
  }

  if (lowered == NULL || nexus_identity_uuid_is_nil(suggestion->other)) {
    return 1u;
  }

  out_buckets[1]        = *lowered;
  out_buckets[1].amount = lowered->amount > suggestion->amount ? lowered->amount - suggestion->amount : 0;

  return FAUSTUS_SUGGESTION_BUCKETS;
}
