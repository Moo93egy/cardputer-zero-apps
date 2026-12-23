#include "teams.h"

#include <cstdlib>

namespace zk {

const Team kTeams[kTeamCount] = {
    // Africa
    {"Morocco", "MAR", 0, {0xC1272D, 0x006233, 0xC1272D}, {0xF4F4F4, 0xF4F4F4, 0xF4F4F4}, 4, 4, 5,
     {"Berrahou", "Idrouch", "El Fassani", "Tazrouti", "Zerhouni", "Lamghari"}},
    {"Senegal", "SEN", 0, {0xF6F6F0, 0xF6F6F0, 0xF6F6F0}, {0x11864A, 0x11864A, 0x11864A}, 5, 4, 3,
     {"Ndiongue", "Samboura", "Diakhoumpa", "Badiane", "Fayeck", "Tounkari"}},
    {"Egypt", "EGY", 0, {0xCE1126, 0xF4F4F4, 0x1A1A1A}, {0xF4F4F4, 0x1A1A1A, 0xF4F4F4}, 4, 4, 3,
     {"El Naggari", "Shafiky", "Gaberani", "Mansouri", "Tahawy", "Khalifawi"}},
    {"Nigeria", "NGA", 0, {0x0B8A4A, 0xF4F4F4, 0x0B8A4A}, {0xF4F4F4, 0x0B8A4A, 0xF4F4F4}, 5, 4, 2,
     {"Okwudire", "Adebanji", "Nwachi", "Balogede", "Ezenduka", "Olarewu"}},
    {"Cameroon", "CMR", 0, {0x007A5E, 0xCE1126, 0xFCD116}, {0xFCD116, 0x007A5E, 0xFCD116}, 4, 3, 3,
     {"Mbarga-Tol", "Ngassam", "Essombe", "Tchouala", "Fokoua", "Ateba-Nki"}},
    // Asia
    {"Japan", "JPN", 1, {0x1B2A78, 0xF4F4F4, 0x1B2A78}, {0xF4F4F4, 0x1B2A78, 0xF4F4F4}, 5, 3, 4,
     {"Tanabe", "Morikado", "Hayashida", "Kisaragi", "Onodera", "Fujimaki"}},
    {"South Korea", "KOR", 1, {0xE0313B, 0x1A1A1A, 0xE0313B}, {0xF4F4F4, 0x2A2A6A, 0xF4F4F4}, 5, 3, 3,
     {"Seo Jin-ha", "Baek Do-su", "Yoon Tae-ro", "Nam Hyeok", "Ryu Se-min", "Cha Min-gyu"}},
    {"Saudi Arabia", "KSA", 1, {0xF4F4F4, 0xF4F4F4, 0x0B7A43}, {0x0B7A43, 0x0B7A43, 0x0B7A43}, 3, 3, 3,
     {"Al-Harthani", "Al-Zubaid", "Al-Qurash", "Al-Mutlaqi", "Al-Shahwan", "Al-Ruwaysi"}},
    {"Iran", "IRN", 1, {0xF4F4F4, 0xF4F4F4, 0xF4F4F4}, {0xD8262C, 0xD8262C, 0xD8262C}, 3, 4, 4,
     {"Rostamani", "Karimzad", "Daneshi", "Moradian", "Shirvand", "Golzari"}},
    {"Iraq", "IRQ", 1, {0x0A7D46, 0x0A7D46, 0x0A7D46}, {0xF4F4F4, 0x1A1A1A, 0xF4F4F4}, 3, 3, 3,
     {"Al-Janabi", "Salmanawi", "Hameedi", "Rashidan", "Al-Basrawi", "Tariqan"}},
    // Europe
    {"France", "FRA", 2, {0x21304D, 0xF4F4F4, 0xD8262C}, {0xF4F4F4, 0x21304D, 0xF4F4F4}, 5, 5, 4,
     {"Delacourt", "Marchandeau", "Beaurivage", "Vasselin", "Lemarque", "Dubreuil"}},
    {"England", "ENG", 2, {0xF4F4F4, 0x1B2550, 0xF4F4F4}, {0xC8202B, 0xF4F4F4, 0xC8202B}, 4, 5, 4,
     {"Hartwick", "Aldersley", "Pembrooke", "Thornbury", "Whitlock", "Ravensby"}},
    {"Spain", "ESP", 2, {0xC60B1E, 0x1B2A5A, 0xC60B1E}, {0xF7E7A0, 0xF7E7A0, 0xF7E7A0}, 4, 4, 5,
     {"Arizmendi", "Valderas", "Montesino", "Quiroga", "Belloso", "Echevarri"}},
    {"Germany", "GER", 2, {0xF4F4F4, 0x1A1A1A, 0xF4F4F4}, {0x1F5A3C, 0xF4F4F4, 0x1F5A3C}, 4, 4, 4,
     {"Brandtner", "Kesselring", "Vogelsang", "Hollmann", "Lindauer", "Steinfurt"}},
    {"Portugal", "POR", 2, {0xB01020, 0x0A6B3B, 0xB01020}, {0xF4F4F4, 0xF4F4F4, 0xF4F4F4}, 4, 5, 3,
     {"Magalhosa", "Teixeiro", "Valadar", "Figueiral", "Sequeira", "Montalvo"}},
    // North America
    {"USA", "USA", 3, {0xF4F4F4, 0x1B2A5A, 0xF4F4F4}, {0x1F3C88, 0x1F3C88, 0xC8202B}, 5, 3, 3,
     {"Callahorn", "Redfield", "Maddox", "Winslow", "Delgadillo", "Brookhart"}},
    {"Mexico", "MEX", 3, {0x0B6B45, 0xF4F4F4, 0xC8202B}, {0x1A1A1A, 0x1A1A1A, 0x1A1A1A}, 4, 4, 3,
     {"Ocaranza", "Villasana", "Tejeda", "Barragan", "Zepedas", "Olmedillo"}},
    {"Canada", "CAN", 3, {0xD52B1E, 0xD52B1E, 0xD52B1E}, {0xF4F4F4, 0xF4F4F4, 0xF4F4F4}, 5, 3, 2,
     {"Beauchesne", "MacAllen", "Osgoode", "Tremblade", "Fairbairn", "Lachance"}},
    {"Costa Rica", "CRC", 3, {0xC8202B, 0x1F3C88, 0xF4F4F4}, {0xF4F4F4, 0xF4F4F4, 0xF4F4F4}, 3, 3, 4,
     {"Navarosa", "Solanilla", "Calderas", "Solorza", "Brenesco", "Cartagena"}},
    {"Jamaica", "JAM", 3, {0xF9C80E, 0x1A1A1A, 0xF9C80E}, {0x1A1A1A, 0x0B8A4A, 0x1A1A1A}, 5, 2, 2,
     {"Blakewell", "Powellson", "Grantley", "Morrisey", "Campbelle", "Whytely"}},
    // South America
    {"Argentina", "ARG", 4, {0x75AADB, 0x1A1A1A, 0xF4F4F4}, {0x3B2F6B, 0x3B2F6B, 0x3B2F6B}, 4, 5, 4,
     {"Bertolozzi", "Gandolfo", "Pereyra-Paz", "Sarmiento", "Ibarguren", "Lunardelli"}},
    {"Brazil", "BRA", 4, {0xF9DC2C, 0x1F4FA8, 0xF4F4F4}, {0x1F4FA8, 0xF4F4F4, 0x1F4FA8}, 5, 5, 3,
     {"Anselmo", "Tavarinho", "Gersinho", "Benedettinho", "Wendelson", "Caetanel"}},
    {"Uruguay", "URU", 4, {0x6CB4E4, 0x1A1A1A, 0x1A1A1A}, {0xF4F4F4, 0xF4F4F4, 0xF4F4F4}, 3, 4, 5,
     {"Etcheverri", "Olaverri", "Barrenechea", "Scarone-Gil", "Nandezi", "Pivotti"}},
    {"Colombia", "COL", 4, {0xFCD116, 0x1B2A5A, 0xC8202B}, {0x1B2A5A, 0x1B2A5A, 0x1B2A5A}, 4, 4, 3,
     {"Ortegon", "Arbelaez", "Mosqueda", "Bejarana", "Restrepal", "Zuletara"}},
    {"Chile", "CHI", 4, {0xD52B1E, 0x1F3C88, 0xF4F4F4}, {0xF4F4F4, 0xF4F4F4, 0xF4F4F4}, 4, 3, 3,
     {"Riquelmar", "Huenchul", "Llanquihue", "Arancibio", "Pizarral", "Curilem"}},
    // Oceania
    {"Australia", "AUS", 5, {0xF7B90F, 0x0B5D3B, 0xF4F4F4}, {0x17324D, 0x17324D, 0x17324D}, 4, 3, 4,
     {"Kellerby", "Barwick", "Dunstan", "Hargreave", "Mulholland", "Stavros-Lee"}},
    {"New Zealand", "NZL", 5, {0xF4F4F4, 0xF4F4F4, 0xF4F4F4}, {0x1A1A1A, 0x1A1A1A, 0x1A1A1A}, 3, 3, 3,
     {"Tamahana", "Rutherglen", "Parekura", "Ashcombe", "Wairangi", "Colborne"}},
    {"Fiji", "FIJ", 5, {0xF4F4F4, 0x1A1A1A, 0x1A1A1A}, {0x62B5E5, 0x1A1A1A, 0x62B5E5}, 4, 2, 2,
     {"Vakarewa", "Naulumatu", "Tuivasani", "Kolinisau", "Drauniba", "Ravouvou"}},
    {"Tahiti", "TAH", 5, {0xD52B1E, 0xF4F4F4, 0xD52B1E}, {0xF4F4F4, 0xD52B1E, 0xF4F4F4}, 3, 2, 2,
     {"Teriitahi", "Vahirora", "Maihota", "Tehauri", "Faaruia", "Temarama"}},
    {"Papua N. Guinea", "PNG", 5, {0xD52B1E, 0x1A1A1A, 0xF9C80E}, {0xF9C80E, 0x1A1A1A, 0xF9C80E}, 3, 3, 2,
     {"Kapindo", "Warisan", "Tokawai", "Semolo", "Gunemba", "Yanumi"}},
    // Clubs
    {"Northgate United", "NGU", 6, {0xC8101E, 0xF4F4F4, 0x1A1A1A}, {0x1A1A1A, 0x1A1A1A, 0x1A1A1A}, 4, 5, 4,
     {"Vandermolen", "Ashworthy", "Lindqvarn", "Osei-Brooke", "Carrington", "Silvestrini"}},
    {"Real Castellana", "RCA", 6, {0xF7F7F7, 0xF7F7F7, 0xF7F7F7}, {0x5B3A8C, 0x5B3A8C, 0x5B3A8C}, 5, 5, 4,
     {"Kostalidis", "Alarconte", "Drachmann", "Horvatin", "Valdirene", "Belkacemi"}},
    {"Atletic Rambla", "ARB", 6, {0x8A1538, 0x1B2A78, 0x1B2A78}, {0xF2D64B, 0xF2D64B, 0xF2D64B}, 5, 4, 4,
     {"Ter Haagen", "Puigcerda", "Etxalar", "Montfalco", "Sant-Oriol", "Zielkowicz"}},
    {"FC Isarstadt", "ISA", 6, {0xD5001C, 0xD5001C, 0xF4F4F4}, {0x22252B, 0x22252B, 0x22252B}, 4, 5, 5,
     {"Neubauer", "Diabankou", "Reitmayer", "Falkenrath", "Nowatzki", "Hirschbeck"}},
    {"Stella Milano", "STM", 6, {0x1450A3, 0x1A1A1A, 0x1A1A1A}, {0xF4F4F4, 0xF4F4F4, 0xF4F4F4}, 4, 4, 5,
     {"Castagnola", "Brambati", "Yildirhan", "Sormanni", "Montechiaro", "Lagrassa"}},
};

Stats stats_of(const Team& t) {
  const auto scale = [](int v, float step) { return 1 + (static_cast<float>(v) - 3.5f) * step; };
  return {scale(t.speed, .02f), scale(t.shot, .035f), scale(t.defence, .06f)};
}

bool clash(const Kit& a, const Kit& b) {
  int d = 0;
  for (int shift = 0; shift <= 16; shift += 8)
    d += std::abs(static_cast<int>(a.shirt >> shift & 255) - static_cast<int>(b.shirt >> shift & 255));
  return d < 190;
}

}  // namespace zk
