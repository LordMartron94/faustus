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

  NEXUS_PROGRAM_PRECONDITION_ALWAYS(each > 0, "faustus: what is added per period is above zero");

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

static const FaustusTarget *f_suggestion_target(const FaustusRules *rules, NexusUUID virtual_account) {
  uint32 index;

  for (index = 0u; index < rules->target_count; index++) {
    if (nexus_uint128_compare(rules->targets[index].virtual_account, virtual_account)) {
      return &rules->targets[index];
    }
  }

  return NULL;
}

/* Whether money of the account is for bills or for a target with a date. */
static boolean f_suggestion_is_spoken_for(const FaustusSuggestionBooks *books, NexusUUID virtual_account) {
  const FaustusTarget *target = f_suggestion_target(books->rules, virtual_account);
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
    FaustusDay               from       = commitment->since > schedule->rhythm.start ? commitment->since : schedule->rhythm.start;
    FaustusExpected         *expected;
    FaustusFault             fault;
    uint32                   found = 0u;
    uint32                   each;

    if (schedule->income || !nexus_uint128_compare(schedule->virtual_account, virtual_account) || from >= books->today) {
      continue;
    }

    fault = faustus_schedule_expected(commitment, from, books->today - 1, NULL, 0u, &found);

    if (fault != FF_CAPACITY) {
      if (fault != FF_NONE) {
        return fault;
      }

      continue;
    }

    expected = (FaustusExpected *)nexus_data_arena_allocate(arena, (uint_large)found * NEXUS_SIZEOF(*expected));
    fault    = faustus_schedule_expected(commitment, from, books->today - 1, expected, found, &found);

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

  if (is_buffer || f_suggestion_is_spoken_for(books, virtual_account)) {
    return FALSE;
  }

  is_returning = faustus_waterfall_leftover(books->rules, virtual_account, NULL) == FL_RETURN;

  return source == FSS_RETURNING ? is_returning : !is_returning && f_suggestion_target(books->rules, virtual_account) == NULL;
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
  uint32 at;

  for (index = 0u; index < count; index++) {
    const FaustusVirtualAccount *account = &books->chart->virtual_accounts[index];

    for (at = index; at > 0u && f_id_precedes(account->id, accounts[at - 1u].id); at--) {
      accounts[at] = accounts[at - 1u];
    }

    accounts[at].id     = account->id;
    accounts[at].closed = account->closed;
    accounts[at].held   = faustus_balances_virtual(books->balances, account->id, books->rules->currency);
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

  if (given <= 0) {
    return;
  }

  f_suggestion_add(list, FSK_IDLE_MONEY, subject, faustus_ledger_unassigned_id(), given, state);
  *unassigned -= given;
}

FaustusFault faustus_suggestion_moves(const FaustusSuggestionBooks *books, FaustusSuggestion *out_suggestions, uint32 capacity, uint32 *out_count) {
  FaustusSuggestionList     list = {out_suggestions, capacity, 0u};
  FaustusSuggestionAccount *accounts;
  FaustusAmount            *placed; /* to each account for its overdue bills, by its place */
  FaustusAmount             unassigned = faustus_balances_virtual(books->balances, faustus_ledger_unassigned_id(), books->rules->currency);
  uint64                    state;
  uint32                    count = books->chart->virtual_account_count;
  uint32                    placed_before;
  NexusDataArena            arena;
  FaustusFault              fault = FF_NONE;
  uint32                    index;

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
    const FaustusTarget *target = f_suggestion_target(books->rules, accounts[index].id);
    FaustusAmount        held   = accounts[index].held > 0 ? accounts[index].held : 0;

    if (target != NULL && target->by != FAUSTUS_DAY_NONE && !accounts[index].closed) {
      f_suggestion_place(&list, accounts[index].id, target->amount - held - placed[index], &unassigned, state);
    }
  }

  for (index = 0u; fault == FF_NONE && index < count; index++) {
    const FaustusTarget *target = f_suggestion_target(books->rules, accounts[index].id);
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

  return fault != FF_NONE ? fault : list.count > capacity ? FF_CAPACITY : FF_NONE;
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
  FaustusSuggestionList list  = {out_suggestions, capacity, 0u};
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
      uint32        times = f_suggestion_nets(nets, sign, amounts);
      FaustusAmount middle;

      if (times < FAUSTUS_SUGGESTION_MOVE_TIMES) {
        continue;
      }

      middle = times % 2u == 1u ? amounts[times / 2u] : amounts[(times / 2u) - 1u] + ((amounts[times / 2u] - amounts[(times / 2u) - 1u]) / 2);
      f_suggestion_add(&list, FSK_REPEATED_MOVE, sign > 0 ? move->into : move->from, sign > 0 ? move->from : move->into, middle,
                       faustus_suggestion_state(latest, sign));
    }
  }

  *out_count = list.count;

  return list.count > capacity ? FF_CAPACITY : FF_NONE;
}
