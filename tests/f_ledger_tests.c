#include <nexus.h>
#include <blaze.h>

#include <faustus.h>

#define F_CHECK(condition) NEXUS_PROGRAM_ASSERT_ALWAYS((condition), "check failed: " #condition)

static void f_currencies_check(void) {
  FaustusCurrency euro = FAUSTUS_CURRENCY_NONE;
  FaustusCurrency other;
  char            code[FAUSTUS_CURRENCY_CODE_CAPACITY];

  F_CHECK(faustus_money_currency_parse("EUR", &euro));
  F_CHECK(euro != FAUSTUS_CURRENCY_NONE);
  F_CHECK(faustus_money_currency_digits(euro) == 2u);

  faustus_money_currency_write(euro, code);
  F_CHECK(nexus_strings_string_equals(code, "EUR"));

  F_CHECK(faustus_money_currency_parse("JPY", &other) && faustus_money_currency_digits(other) == 0u && other != euro);
  F_CHECK(faustus_money_currency_parse("KWD", &other) && faustus_money_currency_digits(other) == 3u);
  F_CHECK(faustus_money_currency_parse("CLF", &other) && faustus_money_currency_digits(other) == 4u);

  other = euro;
  F_CHECK(!faustus_money_currency_parse("eur", &other));
  F_CHECK(!faustus_money_currency_parse("EURO", &other));
  F_CHECK(!faustus_money_currency_parse("EU", &other));
  F_CHECK(!faustus_money_currency_parse("", &other));
  F_CHECK(!faustus_money_currency_parse("XXX", &other));
  F_CHECK(other == euro); /* a refusal writes nothing */
}

static void f_faults_check(void) {
  uint32 fault;

  F_CHECK(faustus_fault_describe(FF_NONE)[0] == '\0');

  for (fault = 1u; fault < (uint32)FF_COUNT; fault++) {
    F_CHECK(faustus_fault_describe((FaustusFault)fault)[0] != '\0');
  }
}

int main(void) {
  f_currencies_check();
  f_faults_check();

  return 0;
}
