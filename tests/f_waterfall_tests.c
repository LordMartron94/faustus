/*
The waterfall: how a period's money is split to the cent, what each bucket asks
and gets, and the moves a confirmed division still needs.
*/
#include <nexus.h>

#include <faustus.h>

#define F_CHECK(condition) NEXUS_PROGRAM_ASSERT_ALWAYS((condition), "check failed: " #condition)

/* Small numbers as IDs: the order of the number is the order of the ID. */
static NexusUUID f_id(uint64 number) {
  NexusUUID id = nexus_identity_uuid_nil();

  id.lo = number;

  return id;
}

static FaustusPart f_part(uint64 number, uint64 weight) {
  FaustusPart part;

  part.id     = f_id(number);
  part.weight = weight;

  return part;
}

static void f_apportion_test(void) {
  FaustusPart   parts[3];
  FaustusAmount shares[3];

  parts[0] = f_part(3u, 1u);
  parts[1] = f_part(1u, 1u);
  parts[2] = f_part(2u, 1u);

  /* 100 in three: 33.33 each, and the cent left over goes to the smallest ID. */
  F_CHECK(faustus_money_apportion(100, parts, 3u, shares) == FF_NONE);
  F_CHECK(shares[0] == 33 && shares[1] == 34 && shares[2] == 33);

  /* The largest fraction goes first, whatever its ID: 0.2, 0.5 and 0.3 of a cent over 1, 5 and 3. */
  parts[0] = f_part(1u, 2u);
  parts[1] = f_part(3u, 5u);
  parts[2] = f_part(2u, 3u);
  F_CHECK(faustus_money_apportion(11, parts, 3u, shares) == FF_NONE);
  F_CHECK(shares[0] == 2 && shares[1] == 6 && shares[2] == 3);

  /* What goes back is split the same way, below zero. */
  F_CHECK(faustus_money_apportion(-11, parts, 3u, shares) == FF_NONE);
  F_CHECK(shares[0] == -2 && shares[1] == -6 && shares[2] == -3);

  /* A weight of nothing gets nothing, and the largest amounts and weights do not overflow. */
  parts[0] = f_part(1u, UINT64_MAX_VAL);
  parts[1] = f_part(2u, UINT64_MAX_VAL);
  parts[2] = f_part(3u, 0u);
  F_CHECK(faustus_money_apportion(INT64_MAX_VAL, parts, 3u, shares) == FF_NONE);
  F_CHECK(shares[0] == (INT64_MAX_VAL / 2) + 1 && shares[1] == INT64_MAX_VAL / 2 && shares[2] == 0);
  F_CHECK(faustus_money_apportion(INT64_MIN_VAL, parts, 3u, shares) == FF_NONE);
  F_CHECK(shares[0] == INT64_MIN_VAL / 2 && shares[1] == INT64_MIN_VAL / 2);
}

static FaustusLayer f_layer(uint64 number, uint32 rank) {
  FaustusLayer layer;

  layer.id   = f_id(number);
  layer.rank = rank;

  return layer;
}

/* A bucket of its own virtual account, numbered 100 above it. */
static FaustusBucket f_bucket(uint64 number, uint64 layer, FaustusBucketKind kind, uint32 priority) {
  FaustusBucket bucket;

  nexus_memory_object_clear(bucket);
  bucket.id              = f_id(number);
  bucket.layer           = f_id(layer);
  bucket.virtual_account = f_id(number + 100u);
  bucket.kind            = kind;
  bucket.priority        = priority;

  return bucket;
}

static FaustusBucket f_fixed(uint64 number, uint64 layer, FaustusAmount amount, FaustusAmount minimum, uint32 priority) {
  FaustusBucket bucket = f_bucket(number, layer, FBK_FIXED, priority);

  bucket.amount  = amount;
  bucket.minimum = minimum;

  return bucket;
}

static FaustusBucket f_percent(uint64 number, uint64 layer, uint32 points, boolean of_income) {
  FaustusBucket bucket = f_bucket(number, layer, FBK_PERCENT, 0u);

  bucket.points    = points;
  bucket.of_income = of_income;

  return bucket;
}

static FaustusBucket f_remainder(uint64 number, uint64 layer, uint32 weight) {
  FaustusBucket bucket = f_bucket(number, layer, FBK_REMAINDER, 0u);

  bucket.weight = weight;

  return bucket;
}

/* Divides the income and returned money, and checks what each bucket gets, in the order of the buckets. */
static void f_divide_check(const FaustusLayer *layers, uint32 layer_count, const FaustusBucket *buckets, uint32 bucket_count, FaustusAmount income,
                           FaustusAmount returned, const FaustusAmount *given) {
  FaustusPeriodFigures figures;
  FaustusBucketShare   shares[8];
  FaustusRules         rules;
  uint32               index;

  nexus_memory_object_clear(rules);
  nexus_memory_object_clear(figures);
  rules.layers       = layers;
  rules.layer_count  = layer_count;
  rules.buckets      = buckets;
  rules.bucket_count = bucket_count;
  figures.income     = income;
  figures.returned   = returned;

  F_CHECK(faustus_waterfall_divide(&rules, &figures, shares) == FF_NONE);

  for (index = 0u; index < bucket_count; index++) {
    F_CHECK(nexus_uint128_compare(shares[index].bucket, buckets[index].id));
    F_CHECK(nexus_uint128_compare(shares[index].virtual_account, buckets[index].virtual_account));

    if (shares[index].given != given[index]) {
      NEXUS_PROGRAM_CHECK(nexus_stdio_stderr_write_formatted("bucket %u is given %d, not %d\n", index, (int)shares[index].given, (int)given[index]));
    }

    F_CHECK(shares[index].given == given[index]);
    F_CHECK(shares[index].asked >= shares[index].given);
  }
}

/* Rent above living above what is free: minimums first, then layer by layer, the higher priority first. */
static void f_minimum_and_priority_test(void) {
  FaustusLayer  layers[3];
  FaustusBucket buckets[4];
  FaustusAmount enough[4] = {100000, 50000, 30000, 40000};
  FaustusAmount scarce[4] = {100000, 20000, 20000, 10000};
  FaustusAmount little[4] = {0, 15000, 0, 0};

  layers[0]  = f_layer(3u, 3u);
  layers[1]  = f_layer(1u, 1u);
  layers[2]  = f_layer(2u, 2u);
  buckets[0] = f_fixed(1u, 1u, 100000, 0, 1u);
  buckets[1] = f_fixed(2u, 2u, 50000, 20000, 1u);
  buckets[2] = f_fixed(3u, 2u, 30000, 0, 2u);
  buckets[3] = f_remainder(4u, 3u, 1u);

  buckets[3].minimum = 10000;

  /* The remainder's minimum is reserved first and its share of what is left comes on top. */
  enough[3] = 40000;
  f_divide_check(layers, 3u, buckets, 4u, 220000, 0, enough);
  f_divide_check(layers, 3u, buckets, 4u, 150000, 0, scarce);
  /* The minimums alone are more than the money: the higher layer's is filled first. */
  f_divide_check(layers, 3u, buckets, 4u, 15000, 0, little);
}

static void f_proportion_test(void) {
  FaustusLayer  layer = f_layer(1u, 1u);
  FaustusBucket buckets[3];
  FaustusAmount half[2]   = {15000, 5000};
  FaustusAmount thirds[3] = {3334, 3333, 3333};
  FaustusAmount floors[3] = {3334, 3333, 3333};

  buckets[0] = f_fixed(1u, 1u, 30000, 0, 1u);
  buckets[1] = f_fixed(2u, 1u, 10000, 0, 1u);
  f_divide_check(&layer, 1u, buckets, 2u, 20000, 0, half);

  buckets[0] = f_fixed(1u, 1u, 10000, 0, 1u);
  buckets[1] = f_fixed(2u, 1u, 10000, 0, 1u);
  buckets[2] = f_fixed(3u, 1u, 10000, 0, 1u);
  f_divide_check(&layer, 1u, buckets, 3u, 10000, 0, thirds);

  /* Minimums that do not fit share the same way. */
  buckets[0].minimum = 10000;
  buckets[1].minimum = 10000;
  buckets[2].minimum = 10000;
  f_divide_check(&layer, 1u, buckets, 3u, 10000, 0, floors);
}

/*
EUR 3,000 of income and EUR 100 returned: rent first; then 10 percent of what is
left and 20 percent of the income; then the rest, two parts to one.
*/
static void f_percent_and_remainder_test(void) {
  FaustusLayer  layers[3];
  FaustusBucket buckets[5];
  FaustusAmount given[5] = {100000, 21000, 60000, 86000, 43000};
  FaustusAmount down[2]  = {33, 67};
  FaustusAmount below[2] = {0, 0};
  FaustusAmount held[3]  = {300, 400, 300};

  layers[0]  = f_layer(1u, 1u);
  layers[1]  = f_layer(2u, 2u);
  layers[2]  = f_layer(3u, 3u);
  buckets[0] = f_fixed(1u, 1u, 100000, 0, 1u);
  buckets[1] = f_percent(2u, 2u, 1000u, FALSE);
  buckets[2] = f_percent(3u, 2u, 2000u, TRUE);
  buckets[3] = f_remainder(4u, 3u, 2u);
  buckets[4] = f_remainder(5u, 3u, 0u); /* no weight is one */
  f_divide_check(layers, 3u, buckets, 5u, 300000, 10000, given);

  /* A percentage rounds down and the cent passes on. */
  buckets[0] = f_percent(1u, 1u, 3333u, FALSE);
  buckets[1] = f_remainder(2u, 2u, 1u);
  f_divide_check(layers, 2u, buckets, 2u, 100, 0, down);
  /* Income taken back leaves nothing to divide. */
  f_divide_check(layers, 2u, buckets, 2u, -500, 100, below);

  /* What is reserved for a lower layer's minimum does not enter the layer above it. */
  buckets[0] = f_percent(1u, 1u, 5000u, FALSE);
  buckets[1] = f_fixed(2u, 2u, 400, 400, 1u);
  buckets[2] = f_remainder(3u, 3u, 1u);
  f_divide_check(layers, 3u, buckets, 3u, 1000, 0, held);
}

static FaustusFault f_rules_fault(const FaustusLayer *layers, const FaustusBucket *buckets, uint32 bucket_count, uint32 *out_index) {
  FaustusVirtualAccount virtual_accounts[4];
  FaustusChart          chart;
  FaustusRules          rules;
  uint32                index;

  nexus_memory_object_clear(rules);
  nexus_memory_object_clear(chart);
  rules.layers       = layers;
  rules.layer_count  = 1u;
  rules.buckets      = buckets;
  rules.bucket_count = bucket_count;

  virtual_accounts[0].id     = faustus_ledger_unassigned_id();
  virtual_accounts[0].closed = FALSE;

  for (index = 1u; index < 4u; index++) {
    virtual_accounts[index].id     = f_id(100u + index);
    virtual_accounts[index].closed = index == 3u;
  }

  chart.virtual_accounts      = virtual_accounts;
  chart.virtual_account_count = 4u;

  return faustus_waterfall_rules_check(&rules, &chart, out_index);
}

static void f_rules_test(void) {
  FaustusLayer  layer = f_layer(1u, 1u);
  FaustusBucket buckets[2];
  uint32        at = 9u;

  buckets[0] = f_percent(1u, 1u, 6000u, FALSE);
  buckets[1] = f_percent(2u, 1u, 4000u, TRUE);
  F_CHECK(f_rules_fault(&layer, buckets, 2u, &at) == FF_NONE);

  buckets[1].points = 4001u;
  F_CHECK(f_rules_fault(&layer, buckets, 2u, &at) == FF_PERCENTAGE_OVER && at == 1u);

  buckets[1] = f_fixed(2u, 7u, 100, 0, 1u);
  F_CHECK(f_rules_fault(&layer, buckets, 2u, &at) == FF_RULE_REFERENCE && at == 1u);

  buckets[1] = f_fixed(2u, 1u, -1, 0, 1u);
  F_CHECK(f_rules_fault(&layer, buckets, 2u, NULL) == FF_RULE_AMOUNT);

  buckets[1]                 = f_fixed(2u, 1u, 100, 0, 1u);
  buckets[1].virtual_account = f_id(999u);
  F_CHECK(f_rules_fault(&layer, buckets, 2u, &at) == FF_VIRTUAL_ACCOUNT_UNKNOWN);

  buckets[1].virtual_account = faustus_ledger_unassigned_id();
  F_CHECK(f_rules_fault(&layer, buckets, 2u, &at) == FF_SAME_PLACE);

  buckets[1].virtual_account = f_id(103u);
  F_CHECK(f_rules_fault(&layer, buckets, 2u, &at) == FF_ACCOUNT_CLOSED);

  buckets[1] = f_bucket(2u, 1u, FBK_FILL, 1u);
  F_CHECK(f_rules_fault(&layer, buckets, 2u, &at) == FF_TARGET_MISSING);
}

#define F_EUR_ACCOUNT 50u

static FaustusDay f_day(const char *text) {
  NexusDateTime date;

  F_CHECK(nexus_time_date_parse(text, &date));

  return nexus_time_date_to_days(date);
}

static FaustusCurrency f_euro(void) {
  FaustusCurrency euro;

  F_CHECK(faustus_money_currency_parse("EUR", &euro));

  return euro;
}

/* Money on the one account, for a virtual account. */
static FaustusLine f_money(uint64 virtual_account, FaustusAmount amount) {
  return faustus_ledger_line_money(f_id(F_EUR_ACCOUNT), virtual_account == 0u ? faustus_ledger_unassigned_id() : f_id(virtual_account), f_euro(),
                                   amount, f_day("2026-12-01"));
}

static void f_add(FaustusFigures *figures, const char *day, const char *period, uint32 flags, const FaustusLine *first, const FaustusLine *second) {
  FaustusTransaction transaction;
  FaustusLine        lines[2];

  lines[0] = *first;
  lines[1] = *second;
  faustus_ledger_transaction_init(&transaction, f_id(1u), f_day(day), lines, 2u);
  transaction.flags  = flags;
  transaction.period = period == NULL ? FAUSTUS_DAY_NONE : f_day(period);
  F_CHECK(faustus_figures_add(figures, &transaction) == FF_NONE);
}

/* Money in from the outside world, or out to it below zero. */
static void f_outside(FaustusFigures *figures, const char *day, const char *period, uint32 flags, uint64 virtual_account, FaustusAmount amount) {
  FaustusLine money = f_money(virtual_account, amount);
  FaustusLine other = faustus_ledger_line_other(FAK_OUTSIDE, nexus_identity_uuid_nil(), nexus_identity_uuid_nil(), f_euro(), -amount);

  f_add(figures, day, period, flags, &money, &other);
}

static void f_moved(FaustusFigures *figures, const char *day, const char *period, uint32 flags, uint64 from, uint64 into, FaustusAmount amount) {
  FaustusLine out = f_money(from, -amount);
  FaustusLine in  = f_money(into, amount);

  f_add(figures, day, period, flags, &out, &in);
}

static const FaustusFigure *f_figure(const FaustusPeriodFigures *figures, uint64 virtual_account) {
  uint32 index;

  for (index = 0u; index < figures->account_count; index++) {
    if (nexus_uint128_compare(figures->accounts[index].virtual_account, f_id(virtual_account))) {
      return &figures->accounts[index];
    }
  }

  F_CHECK(!"the virtual account has figures");

  return NULL;
}

/* December's figures, from the transactions around it. */
static void f_figures_test(void) {
  const FaustusPeriodFigures *got;
  NexusDataArena              arena;
  FaustusFigures             *figures;
  FaustusRules                rules;
  FaustusPeriod               december;
  const uint32                divide   = FAUSTUS_TRANSACTION_DIVIDE;
  const uint32                division = FAUSTUS_TRANSACTION_DIVISION;

  nexus_memory_object_clear(rules);
  rules.currency = f_euro();
  december.first = f_day("2026-12-01");
  december.last  = f_day("2026-12-31");
  nexus_data_arena_initialize(&arena);
  figures = faustus_figures_create(&arena, &rules, december, december.first);

  f_outside(figures, "2026-11-25", NULL, divide, 0u, 1000);         /* November's income */
  f_outside(figures, "2026-11-28", "2026-12-01", divide, 0u, 2000); /* counted towards December */
  f_outside(figures, "2026-12-05", NULL, divide, 0u, 3000);         /* December's */
  f_outside(figures, "2026-12-28", "2027-01-01", divide, 0u, 4000); /* counted towards January */
  f_outside(figures, "2026-12-06", NULL, 0u, 0u, 5000);             /* left in Unassigned */
  f_outside(figures, "2026-12-07", NULL, divide, 101u, 600);        /* straight to a virtual account */
  f_outside(figures, "2026-12-07", NULL, divide | FAUSTUS_TRANSACTION_VOID, 0u, 7000);
  f_moved(figures, "2026-11-02", NULL, division, 0u, 101u, 80);  /* November's division */
  f_moved(figures, "2026-12-02", NULL, division, 0u, 101u, 900); /* December's */
  f_moved(figures, "2027-01-02", "2026-12-01", division, 0u, 101u, 50);
  f_moved(figures, "2026-12-03", NULL, 0u, 101u, 102u, 30); /* the owner's own move */
  f_outside(figures, "2026-12-09", NULL, 0u, 101u, -250);
  f_moved(figures, "2026-12-10", NULL, FAUSTUS_TRANSACTION_RETURN, 102u, 0u, 10);

  got = faustus_figures_get(figures);
  F_CHECK(got->period.first == december.first && got->income == 5000 && got->returned == 10);
  F_CHECK(got->bill_count == 0u && got->account_count == 2u);
  F_CHECK(f_figure(got, 101u)->divided == 950 && f_figure(got, 101u)->spent == 250);
  /* 600 + 80 + 900 + 50 - 30: everything up to the period's end, its spending aside. */
  F_CHECK(f_figure(got, 101u)->before_spending == 1600);
  F_CHECK(f_figure(got, 102u)->divided == 0 && f_figure(got, 102u)->spent == 0 && f_figure(got, 102u)->before_spending == 20);

  nexus_data_arena_release(&arena);
}

static boolean f_move_is(const FaustusMove *move, uint64 from, uint64 into, FaustusAmount amount) {
  NexusUUID unassigned = faustus_ledger_unassigned_id();

  return nexus_uint128_compare(move->from, from == 0u ? unassigned : f_id(from)) &&
         nexus_uint128_compare(move->to, into == 0u ? unassigned : f_id(into)) && move->amount == amount;
}

/* Only what the shares and what was divided differ by is moved. */
static void f_difference_test(void) {
  FaustusPeriodFigures figures;
  FaustusFigure        accounts[3];
  FaustusBucketShare   shares[3];
  FaustusMove          moves[4];
  uint32               count = 0u;

  nexus_memory_object_clear(figures);
  nexus_memory_object_clear(accounts);
  nexus_memory_object_clear(shares);

  /* 101 has two buckets; 102 has what it should; 103 lost its bucket. */
  accounts[0].virtual_account = f_id(103u);
  accounts[0].divided         = 70;
  accounts[1].virtual_account = f_id(101u);
  accounts[1].divided         = 100;
  accounts[2].virtual_account = f_id(102u);
  accounts[2].divided         = 40;
  figures.accounts            = accounts;
  figures.account_count       = 3u;

  shares[0].virtual_account = f_id(101u);
  shares[0].given           = 100;
  shares[1].virtual_account = f_id(102u);
  shares[1].given           = 40;
  shares[2].virtual_account = f_id(101u);
  shares[2].given           = 25;

  F_CHECK(faustus_waterfall_difference(&figures, shares, 3u, moves, 4u, &count) == FF_NONE);
  F_CHECK(count == 2u);
  F_CHECK(f_move_is(&moves[0], 0u, 101u, 25));
  F_CHECK(f_move_is(&moves[1], 103u, 0u, 70));

  F_CHECK(faustus_waterfall_difference(&figures, shares, 3u, moves, 1u, &count) == FF_CAPACITY);
  F_CHECK(count == 2u && f_move_is(&moves[0], 0u, 101u, 25));
}

#define F_PROPERTY_ROUNDS  4000u
#define F_PROPERTY_LAYERS  3u
#define F_PROPERTY_BUCKETS 9u
#define F_PROPERTY_GOALS   3u /* virtual accounts with a target, which several buckets may feed */

/* The same numbers on every run: a linear congruential generator. */
static uint64 f_random(uint64 *state, uint64 below) {
  *state = (*state * 6364136223846793005u) + 1442695040888963407u;

  return (*state >> 33) % below;
}

/* A random budget whose percentages fit their layers. */
static void f_random_rules(uint64 *state, FaustusBucket *buckets, uint32 count) {
  uint32 points[F_PROPERTY_LAYERS] = {0u, 0u, 0u};
  uint32 index;

  for (index = 0u; index < count; index++) {
    uint32            layer = (uint32)f_random(state, F_PROPERTY_LAYERS);
    FaustusBucketKind kind  = f_random(state, 3u) == 0u ? FBK_REMAINDER : FBK_FIXED;

    if (kind == FBK_FIXED && f_random(state, 2u) == 0u) {
      kind = FBK_PERCENT;
    }

    buckets[index]           = f_bucket(index + 1u, layer + 1u, kind, (uint32)f_random(state, 3u));
    buckets[index].amount    = (FaustusAmount)f_random(state, 5000u);
    buckets[index].minimum   = f_random(state, 3u) == 0u ? (FaustusAmount)f_random(state, 2000u) : 0;
    buckets[index].weight    = (uint32)f_random(state, 4u);
    buckets[index].of_income = f_random(state, 2u) == 0u;

    /* A third of the fixed ones fill to a need instead: to a target, by its date, or the bills. */
    if (kind == FBK_FIXED && f_random(state, 3u) == 0u) {
      static const FaustusBucketKind needs[3] = {FBK_FILL, FBK_BY_DATE, FBK_BILLS};

      buckets[index].kind            = needs[f_random(state, 3u)];
      buckets[index].virtual_account = f_id(200u + f_random(state, F_PROPERTY_GOALS));

      /* Half of the bills ones with a limit, an amount or a share. */
      if (buckets[index].kind == FBK_BILLS) {
        uint32 limit = (uint32)f_random(state, 4u);

        buckets[index].amount  = limit == 0u ? buckets[index].minimum + 1 + (FaustusAmount)f_random(state, 500u) : 0;
        buckets[index].points  = limit == 1u ? 1u + (uint32)f_random(state, 5000u) : 0u;
        buckets[index].minimum = limit == 1u ? 0 : buckets[index].minimum;
      }
    }

    if (kind == FBK_PERCENT) {
      buckets[index].points = (uint32)f_random(state, 10001u - points[layer]);
      points[layer] += buckets[index].points;
    }
  }
}

/* Divides with one bill of `bill` on the second bucket's account, and gives the shares. */
static void f_limit_divide(const FaustusBucket *buckets, FaustusAmount bill, FaustusAmount income, FaustusBucketShare *out_shares) {
  FaustusLayer         layers[3];
  FaustusPeriodFigures figures;
  FaustusBill          owed;
  FaustusRules         rules;

  layers[0] = f_layer(1u, 1u);
  layers[1] = f_layer(2u, 2u);
  layers[2] = f_layer(3u, 3u);

  nexus_memory_object_clear(rules);
  nexus_memory_object_clear(figures);
  nexus_memory_object_clear(owed);
  owed.virtual_account = buckets[1].virtual_account;
  owed.amount          = bill;
  owed.periods         = 1u;
  figures.income       = income;
  figures.bills        = &owed;
  figures.bill_count   = 1u;
  rules.layers         = layers;
  rules.layer_count    = 3u;
  rules.buckets        = buckets;
  rules.bucket_count   = 3u;

  F_CHECK(faustus_waterfall_divide(&rules, &figures, out_shares) == FF_NONE);
}

/* Cover the bills with a limit: under, at and over it, without one, a yearly bill spread, and a share of the layer or the income. */
static void f_bills_limit_test(void) {
  FaustusBucket      buckets[3];
  FaustusBucketShare shares[3];
  FaustusLayer       layer = f_layer(2u, 1u);

  buckets[0]        = f_fixed(1u, 1u, 20000, 0, 1u);
  buckets[1]        = f_bucket(2u, 2u, FBK_BILLS, 1u);
  buckets[2]        = f_remainder(3u, 3u, 0u);
  buckets[1].amount = 5000;

  f_limit_divide(buckets, 3200, 100000, shares);
  F_CHECK(shares[1].asked == 3200 && shares[1].given == 3200 && shares[1].limit == 5000 && shares[1].needed == 3200);
  F_CHECK(shares[2].given == 76800);

  f_limit_divide(buckets, 5000, 100000, shares);
  F_CHECK(shares[1].given == 5000 && shares[1].needed == 5000 && shares[2].given == 75000);

  /* Over it: the rest passes to the next layer. */
  f_limit_divide(buckets, 6200, 100000, shares);
  F_CHECK(shares[1].asked == 5000 && shares[1].given == 5000 && shares[1].needed == 6200 && shares[2].given == 75000);

  /* Without a limit as before, whatever of_income says. */
  buckets[1].amount    = 0;
  buckets[1].of_income = TRUE;
  f_limit_divide(buckets, 6200, 100000, shares);
  F_CHECK(shares[1].given == 6200 && shares[1].limit < 0 && shares[2].given == 73800);

  /* A tenth of what entered the layer, rounded down; with of_income of the income. */
  buckets[1].of_income = FALSE;
  buckets[1].points    = 1000u;
  f_limit_divide(buckets, 9000, 100009, shares);
  F_CHECK(shares[1].limit == 8000 && shares[1].given == 8000 && shares[1].needed == 9000 && shares[2].given == 72009);

  buckets[1].of_income = TRUE;
  f_limit_divide(buckets, 12000, 100009, shares);
  F_CHECK(shares[1].limit == 10000 && shares[1].given == 10000 && shares[2].given == 70009);

  /* A minimum within a fixed limit is reserved as ever and does not lift it. */
  buckets[1].of_income = FALSE;
  buckets[1].points    = 0u;
  buckets[1].amount    = 5000;
  buckets[1].minimum   = 5000;
  f_limit_divide(buckets, 9000, 22000, shares);
  F_CHECK(shares[0].given == 17000 && shares[1].asked == 5000 && shares[1].given == 5000 && shares[2].given == 0);

  /* Another rule on the account makes up the difference, whether it fills before the bills or after. */
  buckets[1].minimum = 0;

  {
    uint64 layer_of;

    for (layer_of = 1u; layer_of <= 3u; layer_of += 2u) {
      buckets[0]                 = f_fixed(1u, layer_of, 2000, 0, 1u);
      buckets[0].virtual_account = buckets[1].virtual_account;
      f_limit_divide(buckets, 6000, 100000, shares);
      F_CHECK(shares[1].needed == 6000 && shares[1].over == 0);

      /* What they do not make up stays uncovered. */
      buckets[0].amount = 400;
      f_limit_divide(buckets, 6000, 100000, shares);
      F_CHECK(shares[1].needed == 6000 && shares[1].over == 600);
    }
  }

  buckets[0] = f_fixed(1u, 1u, 20000, 0, 1u);

  /* A yearly bill asks its share of each period, and that is what the limit holds. */
  {
    FaustusPeriodFigures figures;
    FaustusBill          yearly;
    FaustusRules         rules;

    nexus_memory_object_clear(rules);
    nexus_memory_object_clear(figures);
    nexus_memory_object_clear(yearly);
    buckets[1].points      = 0u;
    buckets[1].minimum     = 0;
    buckets[1].amount      = 5000;
    yearly.virtual_account = buckets[1].virtual_account;
    yearly.amount          = 120000;
    yearly.periods         = 12u;
    figures.income         = 100000;
    figures.bills          = &yearly;
    figures.bill_count     = 1u;
    rules.layers           = &layer;
    rules.layer_count      = 1u;
    rules.buckets          = &buckets[1];
    rules.bucket_count     = 1u;

    F_CHECK(faustus_waterfall_divide(&rules, &figures, shares) == FF_NONE);
    F_CHECK(shares[0].needed == 10000 && shares[0].given == 5000);
  }

  /* One limit, not both; not over the whole; no minimum above it; a share counts towards no 100 percent. */
  buckets[0] = f_percent(1u, 1u, 10000u, FALSE);
  buckets[1] = f_bucket(2u, 1u, FBK_BILLS, 1u);

  buckets[1].points = 10000u;
  buckets[0].layer  = layer.id;
  buckets[1].layer  = layer.id;
  F_CHECK(f_rules_fault(&layer, buckets, 2u, NULL) == FF_NONE);

  buckets[1].amount = 100;
  F_CHECK(f_rules_fault(&layer, buckets, 2u, NULL) == FF_RULE_AMOUNT);

  buckets[1].amount = 0;
  buckets[1].points = 10001u;
  F_CHECK(f_rules_fault(&layer, buckets, 2u, NULL) == FF_RULE_AMOUNT);

  buckets[1].points  = 0u;
  buckets[1].amount  = 100;
  buckets[1].minimum = 101;
  F_CHECK(f_rules_fault(&layer, buckets, 2u, NULL) == FF_RULE_AMOUNT);

  buckets[1].amount  = 0;
  buckets[1].points  = 100u;
  buckets[1].minimum = 1;
  F_CHECK(f_rules_fault(&layer, buckets, 2u, NULL) == FF_RULE_AMOUNT);
}

/*
Never more than what there is to divide; every unit given or left over, none
left over beside a remainder bucket; and the same whatever order the rules are
listed in.
*/
static void f_property_test(void) {
  FaustusLayer       layers[F_PROPERTY_LAYERS];
  FaustusLayer       turned[F_PROPERTY_LAYERS];
  FaustusBucket      buckets[F_PROPERTY_BUCKETS];
  FaustusBucket      shuffled[F_PROPERTY_BUCKETS];
  FaustusBucketShare shares[F_PROPERTY_BUCKETS];
  FaustusBucketShare again[F_PROPERTY_BUCKETS];

  FaustusTarget     targets[F_PROPERTY_GOALS];
  FaustusFigure     accounts[F_PROPERTY_GOALS];
  FaustusBill       bills[F_PROPERTY_GOALS];
  FaustusPeriodRule monthly;

  uint64 state = 7u;
  uint32 round;
  uint32 index;
  uint32 other;

  for (index = 0u; index < F_PROPERTY_LAYERS; index++) {
    layers[index]                          = f_layer(index + 1u, index + 1u);
    turned[F_PROPERTY_LAYERS - 1u - index] = layers[index];
  }

  for (round = 0u; round < F_PROPERTY_ROUNDS; round++) {
    uint32               count = 1u + (uint32)f_random(&state, F_PROPERTY_BUCKETS);
    FaustusPeriodFigures figures;
    FaustusRules         rules;
    FaustusAmount        given     = 0;
    boolean              may_leave = TRUE;

    nexus_memory_object_clear(rules);
    nexus_memory_object_clear(figures);
    figures.income   = (FaustusAmount)f_random(&state, 20000u) - 1000;
    figures.returned = (FaustusAmount)f_random(&state, 500u);

    f_random_rules(&state, buckets, count);

    rules.layers       = layers;
    rules.layer_count  = F_PROPERTY_LAYERS;
    rules.buckets      = buckets;
    rules.bucket_count = count;

    nexus_memory_object_clear(monthly);
    nexus_memory_object_clear(targets);
    nexus_memory_object_clear(accounts);
    nexus_memory_object_clear(bills);
    monthly.rhythm.every = 1u;
    monthly.rhythm.unit  = FRU_MONTHS;

    for (index = 0u; index < F_PROPERTY_GOALS; index++) {
      targets[index].virtual_account  = f_id(200u + index);
      targets[index].amount           = 1 + (FaustusAmount)f_random(&state, 9000u);
      targets[index].by               = 20000 + (FaustusDay)f_random(&state, 700u);
      accounts[index].virtual_account = targets[index].virtual_account;
      accounts[index].before_spending = (FaustusAmount)f_random(&state, 5000u) - 500;
      bills[index].virtual_account    = targets[index].virtual_account;
      bills[index].amount             = (FaustusAmount)f_random(&state, 9000u);
      bills[index].due                = 20000 + (FaustusDay)f_random(&state, 60u);
      bills[index].periods            = 1u + (uint32)f_random(&state, 12u);
    }

    figures.period.first  = 20000;
    figures.period.last   = 20030;
    figures.accounts      = accounts;
    figures.account_count = F_PROPERTY_GOALS;
    figures.bills         = bills;
    figures.bill_count    = F_PROPERTY_GOALS;
    rules.targets         = targets;
    rules.target_count    = F_PROPERTY_GOALS;
    rules.periods         = &monthly;
    rules.period_count    = 1u;

    F_CHECK(faustus_waterfall_divide(&rules, &figures, shares) == FF_NONE);

    for (index = 0u; index < count; index++) {
      F_CHECK(shares[index].given >= 0 && shares[index].given <= shares[index].asked);
      F_CHECK(shares[index].limit < 0 || shares[index].asked <= shares[index].limit);
      given += shares[index].given;
      may_leave       = may_leave && buckets[index].kind != FBK_REMAINDER;
      shuffled[index] = buckets[index];
    }

    F_CHECK(given <= (figures.income + figures.returned > 0 ? figures.income + figures.returned : 0));
    F_CHECK(may_leave || given == (figures.income + figures.returned > 0 ? figures.income + figures.returned : 0));

    for (index = count - 1u; index > 0u; index--) {
      FaustusBucket kept = shuffled[index];

      other           = (uint32)f_random(&state, index + 1u);
      shuffled[index] = shuffled[other];
      shuffled[other] = kept;
    }

    rules.layers  = turned;
    rules.buckets = shuffled;
    F_CHECK(faustus_waterfall_divide(&rules, &figures, again) == FF_NONE);

    for (index = 0u; index < count; index++) {
      for (other = 0u; other < count; other++) {
        if (nexus_uint128_compare(again[other].bucket, shares[index].bucket)) {
          F_CHECK(again[other].given == shares[index].given && again[other].asked == shares[index].asked);
        }
      }
    }
  }
}

int main(void) {
  f_property_test();
  f_apportion_test();
  f_rules_test();
  f_bills_limit_test();
  f_figures_test();
  f_difference_test();
  f_minimum_and_priority_test();
  f_proportion_test();
  f_percent_and_remainder_test();

  return 0;
}
