#include "unity.h"
#include "xml.h"
#include "errors.h"

#include <string.h>

void setUp(void) {
}

void tearDown(void) {
}

// Helios launch/resume/applist refusal: HTTP 200, status in the root attributes
void test_helios_refusal_is_host_busy(void) {
    char xml[] = "<?xml version=\"1.0\" encoding=\"utf-8\"?><root status_code=\"503\" status_message=\"The host is in use "
                 "by another device. Quit or leave the host on that device first.\"><resume>0</resume></root>";
    const char *message = NULL;
    TEST_ASSERT_EQUAL_INT(GS_HOST_BUSY, xml_status(xml, strlen(xml)));
    TEST_ASSERT_EQUAL_INT(GS_HOST_BUSY, gs_get_error(&message));
    TEST_ASSERT_NOT_NULL(strstr(message, "in use by another device"));
}

// Same status code, other reason (Helios/Sunshine resume with no running app): stays a generic error
void test_other_503_is_generic_error(void) {
    char xml[] = "<root status_code=\"503\" status_message=\"No running app to resume\"><resume>0</resume></root>";
    TEST_ASSERT_EQUAL_INT(GS_ERROR, xml_status(xml, strlen(xml)));
}

void test_ok_status(void) {
    char xml[] = "<root status_code=\"200\"><BusyWithOtherClient>0</BusyWithOtherClient></root>";
    TEST_ASSERT_EQUAL_INT(GS_OK, xml_status(xml, strlen(xml)));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_helios_refusal_is_host_busy);
    RUN_TEST(test_other_503_is_generic_error);
    RUN_TEST(test_ok_status);
    return UNITY_END();
}
