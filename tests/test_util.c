/* See LICENSE for licence details. */
/*
 * Unity suite: util.h helpers used by CSI parsing (production code).
 */
#define _XOPEN_SOURCE 600

#include "../yaft.h"
#include "../conf.h"
#include "../util.h"
#include "unity/unity.h"

void setUp(void) {}
void tearDown(void) {}

void test_dec2num_basic(void)
{
	TEST_ASSERT_EQUAL_INT(0, dec2num(NULL));
	TEST_ASSERT_EQUAL_INT(0, dec2num(""));
	TEST_ASSERT_EQUAL_INT(1000, dec2num("1000"));
	TEST_ASSERT_EQUAL_INT(1006, dec2num("1006"));
}

void test_hex2num_basic(void)
{
	TEST_ASSERT_EQUAL_INT(0, hex2num(NULL));
	TEST_ASSERT_EQUAL_INT(0xFF, hex2num("FF"));
	TEST_ASSERT_EQUAL_INT(0x10, hex2num("10"));
}

void test_my_ceil(void)
{
	TEST_ASSERT_EQUAL_INT(0, my_ceil(0, 5));
	TEST_ASSERT_EQUAL_INT(0, my_ceil(5, 0)); /* div0 guard */
	TEST_ASSERT_EQUAL_INT(3, my_ceil(5, 2));
	TEST_ASSERT_EQUAL_INT(2, my_ceil(4, 2));
	TEST_ASSERT_EQUAL_INT(1, my_ceil(1, 8));
}

void test_parse_arg_basic(void)
{
	struct parm_t parm;
	char buf[] = "1000;1006";

	reset_parm(&parm);
	parse_arg(buf, &parm, ';', isdigit);
	TEST_ASSERT_EQUAL_INT(2, parm.argc);
	TEST_ASSERT_EQUAL_INT(1000, dec2num(parm.argv[0]));
	TEST_ASSERT_EQUAL_INT(1006, dec2num(parm.argv[1]));
}

void test_parse_arg_empty_fields(void)
{
	struct parm_t parm;
	char buf[] = ";1000";

	reset_parm(&parm);
	parse_arg(buf, &parm, ';', isdigit);
	/* behavior of current parse_arg: empty leading field may or may not count */
	TEST_ASSERT_TRUE(parm.argc >= 1);
	TEST_ASSERT_EQUAL_INT(1000, dec2num(parm.argv[parm.argc - 1]));
}

void test_sum(void)
{
	struct parm_t parm;
	char a[] = "1", b[] = "2", c[] = "3";

	reset_parm(&parm);
	add_parm(&parm, a);
	add_parm(&parm, b);
	add_parm(&parm, c);
	TEST_ASSERT_EQUAL_INT(6, sum(&parm));

	reset_parm(&parm);
	TEST_ASSERT_EQUAL_INT(0, sum(&parm));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_dec2num_basic);
	RUN_TEST(test_hex2num_basic);
	RUN_TEST(test_my_ceil);
	RUN_TEST(test_parse_arg_basic);
	RUN_TEST(test_parse_arg_empty_fields);
	RUN_TEST(test_sum);
	return UNITY_END();
}
