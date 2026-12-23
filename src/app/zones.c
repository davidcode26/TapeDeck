#include "app/zones.h"
#include <stddef.h>
#include <string.h>

const zone_t zones[] = {
    { "American Samoa",      "Pago Pago",                       "Pacific/Pago_Pago",    -660, ZR_NONE },
    { "Hawaii",              "Honolulu",                        "Pacific/Honolulu",     -600, ZR_NONE },
    { "Alaska",              "Anchorage",                       "America/Anchorage",    -540, ZR_US },
    { "US Pacific",          "Los Angeles, Seattle, Tijuana",   "America/Los_Angeles",  -480, ZR_US },
    { "US Mountain",         "Denver, Salt Lake City, Calgary", "America/Denver",       -420, ZR_US },
    { "Arizona",             "Phoenix",                         "America/Phoenix",      -420, ZR_NONE },
    { "US Central",          "Chicago, Dallas, Winnipeg",       "America/Chicago",      -360, ZR_US },
    { "Mexico",              "Mexico City, Guadalajara",        "America/Mexico_City",  -360, ZR_NONE },
    { "Central America",     "San José, Guatemala",             "America/Costa_Rica",   -360, ZR_NONE },
    { "US Eastern",          "New York, Miami, Toronto",        "America/New_York",     -300, ZR_US },
    { "Colombia, Peru",      "Bogotá, Lima, Panama",            "America/Bogota",       -300, ZR_NONE },
    { "Canada Atlantic",     "Halifax, Bermuda",                "America/Halifax",      -240, ZR_US },
    { "Puerto Rico",         "San Juan, Santo Domingo",         "America/Puerto_Rico",  -240, ZR_NONE },
    { "Venezuela, Bolivia",  "Caracas, La Paz, Manaus",         "America/Caracas",      -240, ZR_NONE },
    { "Chile",               "Santiago",                        "America/Santiago",     -240, ZR_CHILE },
    { "Newfoundland",        "St. John's",                      "America/St_Johns",     -210, ZR_US },
    { "Brazil",              "São Paulo, Rio de Janeiro",       "America/Sao_Paulo",    -180, ZR_NONE },
    { "Argentina, Uruguay",  "Buenos Aires, Montevideo",        "America/Argentina/Buenos_Aires", -180, ZR_NONE },
    { "Greenland",           "Nuuk",                            "America/Nuuk",         -120, ZR_EU },
    { "Azores",              "Ponta Delgada",                   "Atlantic/Azores",       -60, ZR_EU },
    { "UK, Ireland",         "London, Dublin",                  "Europe/London",           0, ZR_EU },
    { "Portugal",            "Lisbon, Canary Islands",          "Europe/Lisbon",           0, ZR_EU },
    { "Iceland, Ghana",      "Reykjavík, Accra, Dakar",         "Atlantic/Reykjavik",      0, ZR_NONE },
    { "Central Europe",      "Berlin, Paris, Rome, Madrid",     "Europe/Berlin",          60, ZR_EU },
    { "West Africa",         "Lagos, Algiers, Kinshasa",        "Africa/Lagos",           60, ZR_NONE },
    { "Eastern Europe",      "Athens, Helsinki, Kyiv",          "Europe/Athens",         120, ZR_EU },
    { "Israel",              "Jerusalem, Tel Aviv",             "Asia/Jerusalem",        120, ZR_ISRAEL },
    { "Egypt",               "Cairo",                           "Africa/Cairo",          120, ZR_EGYPT },
    { "Southern Africa",     "Johannesburg, Harare",            "Africa/Johannesburg",   120, ZR_NONE },
    { "Turkey",              "Istanbul",                        "Europe/Istanbul",       180, ZR_NONE },
    { "Moscow",              "Moscow, Minsk",                   "Europe/Moscow",         180, ZR_NONE },
    { "Arabia",              "Riyadh, Baghdad, Kuwait",         "Asia/Riyadh",           180, ZR_NONE },
    { "East Africa",         "Nairobi, Addis Ababa",            "Africa/Nairobi",        180, ZR_NONE },
    { "Iran",                "Tehran",                          "Asia/Tehran",           210, ZR_NONE },
    { "Gulf",                "Dubai, Muscat, Baku, Tbilisi",    "Asia/Dubai",            240, ZR_NONE },
    { "Afghanistan",         "Kabul",                           "Asia/Kabul",            270, ZR_NONE },
    { "Pakistan",            "Karachi, Lahore",                 "Asia/Karachi",          300, ZR_NONE },
    { "Central Asia",        "Tashkent, Almaty",                "Asia/Tashkent",         300, ZR_NONE },
    { "India, Sri Lanka",    "Delhi, Mumbai, Colombo",          "Asia/Kolkata",          330, ZR_NONE },
    { "Nepal",               "Kathmandu",                       "Asia/Kathmandu",        345, ZR_NONE },
    { "Bangladesh",          "Dhaka",                           "Asia/Dhaka",            360, ZR_NONE },
    { "Myanmar",             "Yangon",                          "Asia/Yangon",           390, ZR_NONE },
    { "Thailand, Vietnam",   "Bangkok, Hanoi",                  "Asia/Bangkok",          420, ZR_NONE },
    { "Western Indonesia",   "Jakarta",                         "Asia/Jakarta",          420, ZR_NONE },
    { "China, Taiwan",       "Beijing, Hong Kong, Taipei",      "Asia/Shanghai",         480, ZR_NONE },
    { "Singapore, Malaysia", "Singapore, Kuala Lumpur",         "Asia/Singapore",        480, ZR_NONE },
    { "Philippines",         "Manila",                          "Asia/Manila",           480, ZR_NONE },
    { "Western Australia",   "Perth",                           "Australia/Perth",       480, ZR_NONE },
    { "Japan",               "Tokyo, Osaka",                    "Asia/Tokyo",            540, ZR_NONE },
    { "Korea",               "Seoul",                           "Asia/Seoul",            540, ZR_NONE },
    { "Northern Territory",  "Darwin",                          "Australia/Darwin",      570, ZR_NONE },
    { "South Australia",     "Adelaide",                        "Australia/Adelaide",    570, ZR_AU },
    { "Queensland",          "Brisbane",                        "Australia/Brisbane",    600, ZR_NONE },
    { "Eastern Australia",   "Sydney, Melbourne, Hobart",       "Australia/Sydney",      600, ZR_AU },
    { "Solomon Islands",     "Honiara, Nouméa",                 "Pacific/Guadalcanal",   660, ZR_NONE },
    { "New Zealand",         "Auckland, Wellington",            "Pacific/Auckland",      720, ZR_NZ },
    { "Fiji",                "Suva",                            "Pacific/Fiji",          720, ZR_NONE },
    { "Samoa, Tonga",        "Apia, Nukuʻalofa",                "Pacific/Apia",          780, ZR_NONE },
    { "Line Islands",        "Kiritimati",                      "Pacific/Kiritimati",    840, ZR_NONE },
};
const int zones_n = sizeof zones / sizeof *zones;

/* The first such weekday (0 Sunday) on or after that day. min: after midnight, by the zone's winter time or by Greenwich's */
typedef struct { uint8_t month, day, wday; int16_t min; bool greenwich; } turn_t;
static const struct { turn_t on, off; } k_rule[] = {
    [ZR_US]     = { {  3,  8, 0, 120, false }, { 11,  1, 0,   60, false } },     /* second Sunday in March, first in November */
    [ZR_EU]     = { {  3, 25, 0,  60, true  }, { 10, 25, 0,   60, true  } },     /* last Sundays, everywhere at once */
    [ZR_AU]     = { { 10,  1, 0, 120, false }, {  4,  1, 0,  120, false } },
    [ZR_NZ]     = { {  9, 24, 0, 120, false }, {  4,  1, 0,  120, false } },
    [ZR_CHILE]  = { {  9,  2, 0, 240, true  }, {  4,  2, 0,  180, true  } },
    [ZR_ISRAEL] = { {  3, 23, 5, 120, false }, { 10, 25, 0,   60, false } },     /* the Friday before the last Sunday in March */
    [ZR_EGYPT]  = { {  4, 24, 5,   0, false }, { 10, 25, 4, 1380, false } },
};

/* days since 1970 of a date, and the year a day is in (after Howard Hinnant) */
static int64_t day_of(int64_t y, int m, int d)
{
    y -= m <= 2;
    const int64_t era = y / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}
static int64_t year_of(int64_t t)
{
    int64_t y = 1970 + t / 31556952;
    while (day_of(y, 1, 1) * 86400 > t) y--;
    while (day_of(y + 1, 1, 1) * 86400 <= t) y++;
    return y;
}

static int64_t turn(const zone_t *z, const turn_t *t, int64_t y)
{
    int64_t d = day_of(y, t->month, t->day);
    d += (t->wday - (d + 4) % 7 + 7) % 7;                       /* day 0 was a Thursday */
    return d * 86400 + (t->min - (t->greenwich ? 0 : z->min)) * 60;
}

const zone_t *zone_find(const char *id)
{
    for (int i = 0; id && i < zones_n; i++) if (!strcmp(zones[i].id, id)) return &zones[i];
    return NULL;
}

int zone_offset(const zone_t *z, int64_t utc)
{
    if (z->rule == ZR_NONE) return z->min;
    const int64_t y = year_of(utc + z->min * 60), on = turn(z, &k_rule[z->rule].on, y), off = turn(z, &k_rule[z->rule].off, y);
    const bool summer = on < off ? utc >= on && utc < off : utc >= on || utc < off;         /* the southern one goes over New Year */
    return z->min + (summer ? 60 : 0);
}

int64_t zone_utc(const zone_t *z, int64_t local)
{
    const int64_t summer = local - (z->min + 60) * 60;
    return zone_offset(z, summer) != z->min ? summer : local - z->min * 60;
}

int64_t zone_next(const zone_t *z, int64_t utc)
{
    int64_t next = INT64_MAX;
    if (z->rule == ZR_NONE) return next;
    const int64_t y = year_of(utc);
    for (int i = -1; i <= 1; i++) {
        const int64_t t[] = { turn(z, &k_rule[z->rule].on, y + i), turn(z, &k_rule[z->rule].off, y + i) };
        for (int k = 0; k < 2; k++) if (t[k] > utc && t[k] < next) next = t[k];
    }
    return next;
}
