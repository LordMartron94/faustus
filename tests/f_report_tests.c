/* The totals of the analytics views: the periods of a stretch, and what was spent and received. */
#include <nexus.h>

#include <faustus.h>

#include "./f_test.h"

#define F_ROOM 24u

static FaustusDay f_day(const char *text) {
  NexusDateTime date;

  F_CHECK(nexus_time_date_parse(text, &date));

  return nexus_time_date_to_days(date);
}

static FaustusPeriodRule f_monthly(const char *start) {
  FaustusPeriodRule rule;

  rule.rhythm.start = f_day(start);
  rule.rhythm.every = 1u;
  rule.rhythm.unit  = FRU_MONTHS;
  rule.from         = rule.rhythm.start;

  return rule;
}

static boolean f_is(FaustusPeriod period, const char *first, const char *last) {
  return period.first == f_day(first) && period.last == f_day(last);
}

static boolean f_total(const FaustusTotal *total, uint32 period, FaustusFlowKind kind, NexusUUID category, NexusUUID virtual_account,
                       NexusUUID account, NexusUUID party, FaustusAmount amount) {
  return total->period == period && total->kind == kind && nexus_uint128_compare(total->category, category) &&
         nexus_uint128_compare(total->virtual_account, virtual_account) && nexus_uint128_compare(total->account, account) &&
         nexus_uint128_compare(total->party, party) && total->amount == amount;
}

/* Budget periods that start on the 25th, over a stretch that cuts the first and the last. */
static void f_periods_test(void) {
  FaustusPeriodRule rule    = f_monthly("2026-01-25");
  FaustusPeriod     stretch = {0, 0};
  FaustusPeriod     periods[F_ROOM];
  FaustusPeriod     before;
  uint32            count = 0u;

  stretch.first = f_day("2026-10-01");
  stretch.last  = f_day("2026-12-26");

  F_CHECK(faustus_report_periods(&rule, 1u, stretch, periods, F_ROOM, &count) == FF_NONE);
  F_CHECK(count == 4u);
  F_CHECK(f_is(periods[0], "2026-10-01", "2026-10-24"));
  F_CHECK(f_is(periods[1], "2026-10-25", "2026-11-24"));
  F_CHECK(f_is(periods[3], "2026-12-25", "2026-12-26"));
  F_CHECK(faustus_report_periods(&rule, 1u, stretch, periods, 2u, &count) == FF_CAPACITY);
  F_CHECK(count == 4u);

  /* A year is the periods of 12 months, the running one the last. */
  F_CHECK(faustus_report_year(&rule, 1u, f_day("2026-12-26"), &stretch) == FF_NONE);
  F_CHECK(f_is(stretch, "2026-01-25", "2027-01-24"));

  /* The same days a year earlier; a leap day ends where the month does. */
  before = faustus_report_year_before(stretch);
  F_CHECK(f_is(before, "2025-01-25", "2026-01-24"));
  stretch.first = f_day("2028-02-01");
  stretch.last  = f_day("2028-02-29");
  F_CHECK(f_is(faustus_report_year_before(stretch), "2027-02-01", "2027-02-28"));
}

static void f_write(FaustusReport *report, const char *day, NexusUUID party, const FaustusLine *lines, uint32 count, NexusUUID refunds,
                    uint32 flags) {
  FaustusTransaction made;

  faustus_ledger_transaction_init(&made, f_id(100), f_day(day), lines, count);
  made.party   = party;
  made.refunds = refunds;
  made.flags   = flags;
  F_CHECK(faustus_report_add(report, &made) == FF_NONE);
}

/*
Two months of a current account with a groceries and a household virtual
account: a salary, a purchase split over both, a refund of part of it, a
purchase in dollars, a transfer with a fee, a move and a void purchase.
*/
static void f_totals_test(void) {
  NexusUUID current   = f_id(1);
  NexusUUID savings   = f_id(2);
  NexusUUID groceries = f_id(3);
  NexusUUID household = f_id(4);

  NexusUUID food     = f_id(5);
  NexusUUID soap     = f_id(6);
  NexusUUID salary   = f_id(7);
  NexusUUID shop     = f_id(8);
  NexusUUID employer = f_id(9);
  NexusUUID nil      = nexus_identity_uuid_nil();

  FaustusCategory categories[3];
  FaustusChart    chart;
  FaustusPeriod   periods[2];
  FaustusRate     rate;

  FaustusCurrency euro;
  FaustusCurrency dollar;
  FaustusLine     lines[4];
  FaustusTotal    totals[F_ROOM];

  FaustusReport *report;
  NexusDataArena arena;
  uint32         count  = 0u;
  uint32         cursor = 0u;

  nexus_data_arena_initialize(&arena);
  nexus_memory_object_clear(chart);
  nexus_memory_object_clear(categories);
  F_CHECK(faustus_money_currency_parse("EUR", &euro));
  F_CHECK(faustus_money_currency_parse("USD", &dollar));
  categories[0].id     = food;
  categories[1].id     = soap;
  categories[2].id     = salary;
  categories[2].income = TRUE;
  chart.categories     = categories;
  chart.category_count = 3u;

  periods[0].first = f_day("2026-10-01");
  periods[0].last  = f_day("2026-10-31");
  periods[1].first = f_day("2026-11-01");
  periods[1].last  = f_day("2026-11-30");
  rate.from        = dollar;
  rate.to          = euro;
  rate.value       = 50000000; /* 1 dollar is 0.50 euro */

  report = faustus_report_create(&arena, &chart, periods, 2u, &rate, 1u, euro);

  lines[0] = faustus_ledger_line_money(current, nil, euro, 300000, f_day("2026-10-01"));
  lines[1] = faustus_ledger_line_other(FAK_OUTSIDE, nil, salary, euro, -300000);
  f_write(report, "2026-10-01", employer, lines, 2u, nil, 0u);

  /* EUR 60 of food and 40 of soap, paid 75 from groceries and 25 from household. */
  lines[0] = faustus_ledger_line_money(current, groceries, euro, -7500, FAUSTUS_DAY_NONE);
  lines[1] = faustus_ledger_line_money(current, household, euro, -2500, FAUSTUS_DAY_NONE);
  lines[2] = faustus_ledger_line_other(FAK_OUTSIDE, nil, food, euro, 6000);
  lines[3] = faustus_ledger_line_other(FAK_OUTSIDE, nil, soap, euro, 4000);
  f_write(report, "2026-10-31", shop, lines, 4u, nil, 0u);

  lines[0] = faustus_ledger_line_money(current, groceries, euro, 1000, FAUSTUS_DAY_NONE);
  lines[1] = faustus_ledger_line_other(FAK_OUTSIDE, nil, food, euro, -1000);
  f_write(report, "2026-11-02", shop, lines, 2u, f_id(100), 0u);

  lines[0] = faustus_ledger_line_money(current, groceries, dollar, -900, FAUSTUS_DAY_NONE);
  lines[1] = faustus_ledger_line_other(FAK_OUTSIDE, nil, food, dollar, 900);
  f_write(report, "2026-11-03", shop, lines, 2u, nil, 0u);

  lines[0] = faustus_ledger_line_money(current, groceries, euro, -10100, f_day("2026-11-04"));
  lines[1] = faustus_ledger_line_money(savings, groceries, euro, 10000, f_day("2026-11-04"));
  lines[2] = faustus_ledger_line_other(FAK_OUTSIDE, nil, nil, euro, 100);
  f_write(report, "2026-11-04", nil, lines, 3u, nil, 0u);

  f_write(report, "2026-11-05", shop, lines, 3u, nil, FAUSTUS_TRANSACTION_VOID);
  f_write(report, "2026-12-01", shop, lines, 3u, nil, 0u); /* outside the periods */

  for (;;) {
    if (count == F_ROOM || !faustus_report_next(report, &cursor, &totals[count])) {
      break;
    }

    count++;
  }

  /* Per period: spending before income, then by category, virtual account, account and party. */
  F_CHECK(count == 7u);
  F_CHECK(f_total(&totals[0], 0u, FFK_SPENDING, food, groceries, current, shop, 4500));
  F_CHECK(f_total(&totals[1], 0u, FFK_SPENDING, food, household, current, shop, 1500));
  F_CHECK(f_total(&totals[2], 0u, FFK_SPENDING, soap, groceries, current, shop, 3000));
  F_CHECK(f_total(&totals[3], 0u, FFK_SPENDING, soap, household, current, shop, 1000));
  F_CHECK(f_total(&totals[4], 0u, FFK_INCOME, salary, nil, current, employer, 300000));
  F_CHECK(f_total(&totals[5], 1u, FFK_SPENDING, nil, groceries, current, nil, 100));
  F_CHECK(f_total(&totals[6], 1u, FFK_SPENDING, food, groceries, current, shop, -550)); /* 4.50 bought, 10.00 refunded */
}

int main(void) {
  f_periods_test();
  f_totals_test();

  return 0;
}
