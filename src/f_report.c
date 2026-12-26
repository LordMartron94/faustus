/*
What the analytics views show: the budget periods of a stretch, and what was
spent and received in each. Money shows when spent: by the day of a transaction,
whatever period its income is divided in.
*/
#include <nexus.h>

#include <faustus.h>

#include "./f_internal.h"

#define FAUSTUS_REPORT_YEAR_MONTHS 12
#define FAUSTUS_REPORT_CAPACITY    256u

struct FaustusReport {
  const FaustusChart  *chart;
  const FaustusPeriod *periods;
  const FaustusRate   *rates;
  NexusDataList       *totals; /* one for each split of each line, merged when walked */
  NexusDataArena      *arena;

  FaustusTotal *merged;  /* NULL until walked after the last add */
  uint64        amounts; /* the sizes of all totals: while they fit 64 bits, every sum does */
  uint32        merged_count;
  uint32        period_count;
  uint32        rate_count;

  FaustusCurrency currency;
};

FaustusFault faustus_report_periods(const FaustusPeriodRule *rules, uint32 rule_count, FaustusPeriod stretch, FaustusPeriod *out_periods,
                                    uint32 capacity, uint32 *out_count) {
  FaustusDay day   = stretch.first;
  uint32     count = 0u;

  for (;;) {
    FaustusPeriod period;
    FaustusFault  fault;

    if (day > stretch.last) {
      break;
    }

    fault = faustus_period_containing(rules, rule_count, day, &period);

    if (fault != FF_NONE) {
      return fault;
    }

    if (count < capacity) {
      out_periods[count].first = day;
      out_periods[count].last  = period.last < stretch.last ? period.last : stretch.last;
    }

    count++;
    day = period.last + 1;
  }

  *out_count = count;

  return count > capacity ? FF_CAPACITY : FF_NONE;
}

/* The day months later, or earlier; the day itself outside the dates Nexus has. */
static FaustusDay f_report_months_add(FaustusDay day, int64 months) {
  NexusDateTime date;
  NexusDateTime moved;

  if (!nexus_time_date_from_days(day, &date) || !nexus_time_date_add_months(date, months, &moved)) {
    return day;
  }

  return nexus_time_date_to_days(moved);
}

FaustusFault faustus_report_year(const FaustusPeriodRule *rules, uint32 rule_count, FaustusDay day, FaustusPeriod *out_stretch) {
  FaustusPeriod current;
  FaustusPeriod earliest;
  FaustusFault  fault = faustus_period_containing(rules, rule_count, day, &current);

  if (fault == FF_NONE) {
    fault = faustus_period_containing(rules, rule_count, f_report_months_add(current.first, -FAUSTUS_REPORT_YEAR_MONTHS), &earliest);
  }

  if (fault != FF_NONE) {
    return fault;
  }

  /* The first period that starts after the day 12 months before the running one's start. */
  out_stretch->first = earliest.last + 1;
  out_stretch->last  = current.last;

  return FF_NONE;
}

FaustusPeriod faustus_report_year_before(FaustusPeriod stretch) {
  FaustusPeriod before;

  before.first = f_report_months_add(stretch.first, -FAUSTUS_REPORT_YEAR_MONTHS);
  before.last  = f_report_months_add(stretch.last + 1, -FAUSTUS_REPORT_YEAR_MONTHS) - 1;

  return before;
}

FaustusReport *faustus_report_create(NexusDataArena *arena, const FaustusChart *chart, const FaustusPeriod *periods, uint32 period_count,
                                     const FaustusRate *rates, uint32 rate_count, FaustusCurrency currency) {
  FaustusReport *report = (FaustusReport *)nexus_data_arena_allocate(arena, NEXUS_SIZEOF(*report));
  FaustusPeriod *copied = (FaustusPeriod *)nexus_data_arena_allocate(arena, ((uint_large)period_count + 1u) * NEXUS_SIZEOF(*copied));

  if (period_count > 0u) {
    nexus_memory_bytes_copy(periods, copied, (uint_large)period_count * NEXUS_SIZEOF(*copied));
  }

  nexus_memory_object_clear(*report);
  report->chart        = chart;
  report->periods      = copied;
  report->period_count = period_count;
  report->rates        = rates;
  report->rate_count   = rate_count;
  report->currency     = currency;
  report->arena        = arena;
  report->totals       = nexus_data_list_create_in_arena(arena, NEXUS_SIZEOF(FaustusTotal), FAUSTUS_REPORT_CAPACITY);

  return report;
}

/* The index of the period a day is in; period_count when in none. */
static uint32 f_report_period_find(const FaustusReport *report, FaustusDay day) {
  uint32 index;

  for (index = 0u; index < report->period_count; index++) {
    if (day >= report->periods[index].first && day <= report->periods[index].last) {
      break;
    }
  }

  return index;
}

/* A line's amount in the report's currency. */
static FaustusFault f_report_convert(const FaustusReport *report, const FaustusLine *line, FaustusAmount *out_amount) {
  uint32 index;

  if (line->currency == report->currency) {
    *out_amount = line->amount;

    return FF_NONE;
  }

  for (index = report->rate_count; index > 0u; index--) {
    if (report->rates[index - 1u].from == line->currency) {
      return faustus_money_convert(line->amount, &report->rates[index - 1u], out_amount);
    }
  }

  return FF_CURRENCY_UNKNOWN;
}

/* TRUE when money in or out under the line's category is income. */
static boolean f_report_is_income(const FaustusReport *report, const FaustusTransaction *transaction, const FaustusLine *line) {
  uint32 index;

  for (index = 0u; index < report->chart->category_count; index++) {
    if (nexus_uint128_compare(report->chart->categories[index].id, line->category)) {
      return report->chart->categories[index].income;
    }
  }

  return line->amount < 0 && nexus_identity_uuid_is_nil(transaction->refunds);
}

/*
The money lines that paid an outside line, or received it: those of its currency
whose amount has the other sign, else those of any currency that have.
*/
static uint32 f_report_payers(const FaustusTransaction *transaction, const FaustusLine *outside, const FaustusLine **out_lines,
                              FaustusPart *out_parts) {
  uint32 count = 0u;
  uint32 pass;
  uint32 index;

  for (pass = 0u; pass < 2u; pass++) {
    for (index = 0u; index < transaction->line_count; index++) {
      const FaustusLine *line    = &transaction->lines[index];
      boolean            is_side = outside->amount > 0 ? line->amount < 0 : line->amount > 0;

      if (line->account_kind != FAK_MONEY || !is_side || (pass == 0u && line->currency != outside->currency)) {
        continue;
      }

      out_lines[count]        = line;
      out_parts[count].id     = line->virtual_account;
      out_parts[count].weight = line->amount < 0 ? (uint64)0u - (uint64)line->amount : (uint64)line->amount;
      count++;
    }

    if (count > 0u) {
      break;
    }
  }

  return count;
}

FaustusFault faustus_report_add(FaustusReport *report, const FaustusTransaction *transaction) {
  uint32              period  = f_report_period_find(report, transaction->day);
  uint64              amounts = report->amounts;
  const FaustusLine **payers;
  FaustusAmount      *converted;
  FaustusAmount      *shares;
  FaustusPart        *parts;
  FaustusTotal        total;
  uint_large          room = (uint_large)transaction->line_count + 1u;
  uint32              index;

  if ((transaction->flags & FAUSTUS_TRANSACTION_VOID) != 0u || period == report->period_count) {
    return FF_NONE;
  }

  converted = (FaustusAmount *)nexus_data_arena_allocate(report->arena, room * NEXUS_SIZEOF(*converted));

  /* All of it is measured before any of it is counted, so that a refusal changes nothing. */
  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine *line = &transaction->lines[index];
    FaustusFault       fault;
    uint64             size;

    if (line->account_kind != FAK_OUTSIDE) {
      continue;
    }

    fault = f_report_convert(report, line, &converted[index]);

    if (fault != FF_NONE) {
      return fault;
    }

    size = converted[index] < 0 ? (uint64)0u - (uint64)converted[index] : (uint64)converted[index];

    if (size > (uint64)INT64_MAX_VAL - amounts) {
      return FF_OVERFLOW;
    }

    amounts += size;
  }

  report->amounts = amounts;
  report->merged  = NULL;
  payers          = (const FaustusLine **)nexus_data_arena_allocate(report->arena, room * NEXUS_SIZEOF(*payers));
  shares          = (FaustusAmount *)nexus_data_arena_allocate(report->arena, room * NEXUS_SIZEOF(*shares));
  parts           = (FaustusPart *)nexus_data_arena_allocate(report->arena, room * NEXUS_SIZEOF(*parts));

  for (index = 0u; index < transaction->line_count; index++) {
    const FaustusLine *line = &transaction->lines[index];
    uint32             count;
    uint32             payer;

    if (line->account_kind != FAK_OUTSIDE) {
      continue;
    }

    nexus_memory_object_clear(total);
    total.category = line->category;
    total.party    = transaction->party;
    total.period   = period;
    total.kind     = f_report_is_income(report, transaction, line) ? FFK_INCOME : FFK_SPENDING;
    count          = f_report_payers(transaction, line, payers, parts);

    if (total.kind == FFK_INCOME) {
      converted[index] = -converted[index];
    }

    if (count == 0u) {
      total.amount = converted[index];
      (void)nexus_data_list_append(report->totals, &total);

      continue;
    }

    (void)faustus_money_apportion(converted[index], parts, count, shares);

    for (payer = 0u; payer < count; payer++) {
      total.account         = payers[payer]->account;
      total.virtual_account = payers[payer]->virtual_account;
      total.amount          = shares[payer];
      (void)nexus_data_list_append(report->totals, &total);
    }
  }

  return FF_NONE;
}

static int32 f_report_id_compare(NexusUUID first, NexusUUID second) {
  if (nexus_uint128_compare(first, second)) {
    return 0;
  }

  return f_id_precedes(first, second) ? -1 : 1;
}

/* The order totals are walked in; 0 for two that are one. */
static int32 f_report_total_compare(const void *first, const void *second, void *user_data) {
  const FaustusTotal *one   = (const FaustusTotal *)first;
  const FaustusTotal *other = (const FaustusTotal *)second;
  int32               order;

  (void)user_data;

  if (one->period != other->period) {
    return one->period < other->period ? -1 : 1;
  }

  if (one->kind != other->kind) {
    return one->kind < other->kind ? -1 : 1;
  }

  order = f_report_id_compare(one->category, other->category);
  order = order != 0 ? order : f_report_id_compare(one->virtual_account, other->virtual_account);
  order = order != 0 ? order : f_report_id_compare(one->account, other->account);

  return order != 0 ? order : f_report_id_compare(one->party, other->party);
}

/* The totals sorted, those of one period, kind and place added up. */
static void f_report_merge(FaustusReport *report) {
  uint32         count = (uint32)nexus_data_list_length_get(report->totals);
  NexusDataArray sorted;
  FaustusTotal  *merged = (FaustusTotal *)nexus_data_arena_allocate(report->arena, ((uint_large)count + 1u) * NEXUS_SIZEOF(*merged));
  uint32         kept   = 0u;
  uint32         index;

  for (index = 0u; index < count; index++) {
    merged[index] = *(const FaustusTotal *)nexus_data_list_at(report->totals, index);
  }

  if (count > 0u) {
    sorted = nexus_data_array_view_create(merged, NEXUS_SIZEOF(*merged), count);
    nexus_data_array_sort(&sorted, f_report_total_compare, NULL);
  }

  for (index = 0u; index < count; index++) {
    if (kept > 0u && f_report_total_compare(&merged[kept - 1u], &merged[index], NULL) == 0) {
      merged[kept - 1u].amount += merged[index].amount;
    } else {
      merged[kept] = merged[index];
      kept++;
    }
  }

  report->merged       = merged;
  report->merged_count = kept;
}

boolean faustus_report_next(const FaustusReport *report, uint32 *cursor, FaustusTotal *out_total) {
  FaustusReport *own = (FaustusReport *)report;

  if (own->merged == NULL) {
    f_report_merge(own);
  }

  if (*cursor >= own->merged_count) {
    return FALSE;
  }

  *out_total = own->merged[*cursor];
  (*cursor)++;

  return TRUE;
}
