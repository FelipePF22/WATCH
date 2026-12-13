#pragma once
// Fusos horários: nome IANA (o que a geolocalização devolve), rótulo para a tela
// e a regra POSIX usada pelo ESP32 (já com horário de verão quando existe).
// inMenu = aparece na lista de escolha manual.

struct TzEntry {
  const char *iana;
  const char *label;
  const char *posix;
  bool inMenu;
};

static const TzEntry TZ_TABLE[] = {
  // ---- Brasil ----
  {"America/Sao_Paulo",    "Brasília",         "<-03>3", true},
  {"America/Noronha",      "Fernando de Noronha", "<-02>2", true},
  {"America/Manaus",       "Manaus / Cuiabá",  "<-04>4", true},
  {"America/Rio_Branco",   "Rio Branco (AC)",  "<-05>5", true},
  {"America/Bahia",        "Salvador",         "<-03>3", false},
  {"America/Fortaleza",    "Fortaleza",        "<-03>3", false},
  {"America/Recife",       "Recife",           "<-03>3", false},
  {"America/Belem",        "Belém",            "<-03>3", false},
  {"America/Maceio",       "Maceió",           "<-03>3", false},
  {"America/Araguaina",    "Araguaína",        "<-03>3", false},
  {"America/Santarem",     "Santarém",         "<-03>3", false},
  {"America/Cuiaba",       "Cuiabá",           "<-04>4", false},
  {"America/Campo_Grande", "Campo Grande",     "<-04>4", false},
  {"America/Porto_Velho",  "Porto Velho",      "<-04>4", false},
  {"America/Boa_Vista",    "Boa Vista",        "<-04>4", false},
  {"America/Eirunepe",     "Eirunepé",         "<-05>5", false},
  // ---- Américas ----
  {"America/Argentina/Buenos_Aires", "Buenos Aires", "<-03>3", true},
  {"America/Montevideo",   "Montevidéu",       "<-03>3", false},
  {"America/Asuncion",     "Assunção",         "<-03>3", false},
  {"America/Santiago",     "Santiago",         "<-04>4<-03>,M9.1.6/24,M4.1.6/24", true},
  {"America/Lima",         "Lima / Bogotá",    "<-05>5", true},
  {"America/Bogota",       "Bogotá",           "<-05>5", false},
  {"America/Mexico_City",  "Cidade do México", "CST6", true},
  {"America/New_York",     "Nova York",        "EST5EDT,M3.2.0,M11.1.0", true},
  {"America/Toronto",      "Toronto",          "EST5EDT,M3.2.0,M11.1.0", false},
  {"America/Chicago",      "Chicago",          "CST6CDT,M3.2.0,M11.1.0", true},
  {"America/Denver",       "Denver",           "MST7MDT,M3.2.0,M11.1.0", true},
  {"America/Phoenix",      "Phoenix",          "MST7", false},
  {"America/Los_Angeles",  "Los Angeles",      "PST8PDT,M3.2.0,M11.1.0", true},
  {"America/Halifax",      "Halifax",          "AST4ADT,M3.2.0,M11.1.0", false},
  {"Pacific/Honolulu",     "Honolulu",         "HST10", false},
  // ---- Europa / África ----
  {"Atlantic/Azores",      "Açores",           "<-01>1<+00>,M3.5.0/0,M10.5.0/1", false},
  {"Europe/Lisbon",        "Lisboa",           "WET0WEST,M3.5.0/1,M10.5.0", true},
  {"Europe/London",        "Londres",          "GMT0BST,M3.5.0/1,M10.5.0", true},
  {"Europe/Madrid",        "Madri",            "CET-1CEST,M3.5.0,M10.5.0/3", false},
  {"Europe/Paris",         "Paris / Berlim",   "CET-1CEST,M3.5.0,M10.5.0/3", true},
  {"Europe/Berlin",        "Berlim",           "CET-1CEST,M3.5.0,M10.5.0/3", false},
  {"Europe/Rome",          "Roma",             "CET-1CEST,M3.5.0,M10.5.0/3", false},
  {"Europe/Amsterdam",     "Amsterdã",         "CET-1CEST,M3.5.0,M10.5.0/3", false},
  {"Europe/Brussels",      "Bruxelas",         "CET-1CEST,M3.5.0,M10.5.0/3", false},
  {"Europe/Zurich",        "Zurique",          "CET-1CEST,M3.5.0,M10.5.0/3", false},
  {"Europe/Vienna",        "Viena",            "CET-1CEST,M3.5.0,M10.5.0/3", false},
  {"Europe/Stockholm",     "Estocolmo",        "CET-1CEST,M3.5.0,M10.5.0/3", false},
  {"Europe/Athens",        "Atenas",           "EET-2EEST,M3.5.0/3,M10.5.0/4", true},
  {"Europe/Helsinki",      "Helsinque",        "EET-2EEST,M3.5.0/3,M10.5.0/4", false},
  {"Europe/Moscow",        "Moscou",           "MSK-3", true},
  {"Africa/Lagos",         "Lagos",            "WAT-1", false},
  {"Africa/Johannesburg",  "Joanesburgo",      "SAST-2", false},
  // ---- Ásia / Oceania ----
  {"Asia/Dubai",           "Dubai",            "<+04>-4", true},
  {"Asia/Kolkata",         "Índia",            "IST-5:30", true},
  {"Asia/Shanghai",        "Pequim",           "CST-8", true},
  {"Asia/Hong_Kong",       "Hong Kong",        "HKT-8", false},
  {"Asia/Singapore",       "Singapura",        "<+08>-8", false},
  {"Asia/Tokyo",           "Tóquio",           "JST-9", true},
  {"Asia/Seoul",           "Seul",             "KST-9", false},
  {"Australia/Sydney",     "Sydney",           "AEST-10AEDT,M10.1.0,M4.1.0/3", true},
  {"Pacific/Auckland",     "Auckland",         "NZST-12NZDT,M9.5.0,M4.1.0/3", true},
  {"Etc/UTC",              "UTC",              "UTC0", true},
};
static const int TZ_COUNT = sizeof(TZ_TABLE) / sizeof(TZ_TABLE[0]);

// Procura um fuso pelo nome IANA; -1 se não houver na tabela.
static int tzFindIana(const String &iana) {
  for (int i = 0; i < TZ_COUNT; i++)
    if (iana.equals(TZ_TABLE[i].iana)) return i;
  return -1;
}

// Regra POSIX genérica a partir do deslocamento atual em segundos (ex.: -10800 -> "<-03>3").
// Usada quando o fuso não está na tabela; o horário de verão é acompanhado porque
// a geolocalização é repetida periodicamente.
static String tzFromOffset(long offsetSec) {
  long a = labs(offsetSec);
  int h = a / 3600, m = (a % 3600) / 60;
  char name[12], rule[24];
  if (m) snprintf(name, sizeof(name), "<%c%02d%02d>", offsetSec < 0 ? '-' : '+', h, m);
  else   snprintf(name, sizeof(name), "<%c%02d>",     offsetSec < 0 ? '-' : '+', h);
  // POSIX usa o sinal invertido
  if (m) snprintf(rule, sizeof(rule), "%s%s%d:%02d", name, offsetSec <= 0 ? "" : "-", h, m);
  else   snprintf(rule, sizeof(rule), "%s%s%d",      name, offsetSec <= 0 ? "" : "-", h);
  return String(rule);
}
