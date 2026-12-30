#include "testing/testing.hpp"

#include "timetable/name_match.hpp"

namespace name_match_tests
{
using namespace timetable;

UNIT_TEST(NameMatch_Compatible)
{
  TEST(AreNamesCompatible("Chemin de Malepère", "Ch. de Malepère"), ());
  TEST(AreNamesCompatible("Saint-Jean", "St-Jean"), ());
  TEST(AreNamesCompatible("Mairie", "LAFITTE-VIGORDANE - Mairie"), ());
  TEST(AreNamesCompatible("LAFITTE-VIGORDANE - Mairie", "Mairie"), ());
  TEST(AreNamesCompatible("Château d'eau - Carbonne", "CARBONNE - Château d'Eau"), ());
  TEST(AreNamesCompatible("Sœurs", "Soeurs"), ());
}

UNIT_TEST(NameMatch_CommunePrefix)
{
  TEST(AreNamesCompatible("TOULOUSE - Aqueduc (Caousou)", "Aqueduc"), ());
  TEST(AreNamesCompatible("LODEVE - GRAND SOLEIL", "Grand Soleil"), ());
}

UNIT_TEST(NameMatch_NotCompatible)
{
  TEST(!AreNamesCompatible("Italiens", "Mûriers"), ());
  TEST(!AreNamesCompatible("Le Pigeonnier - Dremil-Lafage", "Drémil Le Colombier"), ());
  TEST(!AreNamesCompatible("", "Pastel"), ());
  TEST(!AreNamesCompatible("de la", "Pastel"), ());
  TEST(!AreNamesCompatible("", ""), ());
}
}  // namespace name_match_tests
