// Villagers' families (host only, no SYCL): who's whose partner, parent, child and sibling, worked out
// once from who shares a house, their ages and the seed (so it isn't saved: the same island, the same
// families). Two in a house are a couple, a parent and their grown child, or siblings; one alone and
// getting on is widowed. A few ties reach across houses (a grown child who moved out, a sibling
// married into the next village). Each family (everyone joined by these ties) has a surname. Some
// relatives aren't on the island: a late partner, a parent long gone, one who moved away to the city.
// Kin words are neutral (partner, parent, child, sibling), as villagers are "they" elsewhere.
// Couples who get together in play are errand.hpp's (Village::couples), not here.
#pragma once
#include <algorithm>
#include <array>
#include <cstdio>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

enum { kKinNone = 0, kKinPartner, kKinParent, kKinChild, kKinSibling, kKinGrandparent, kKinGrandchild, kKinAunt, kKinNiece, kKinCousin, kKinInLaw };
static const char *kKinWord[] = {"", "partner", "parent", "child", "sibling", "grandparent", "grandchild", "aunt or uncle", "niece or nephew", "cousin", "in-law"};
// relatives not on the island: what they are to the villager, and where they are
enum { kGoneLate = 0, kGoneAway = 1 };
struct Absent { int kin = kKinParent; int where = kGoneLate; std::string name; int day = -1; };  // (day: passed on during the game, that day)

struct FamilyIn { std::string name; bool woman = false; float age = 40.f; int house = -1, group = 0; };

class Families {
 public:
  std::vector<int> partner;               // their partner on the island (-1: none)
  std::vector<std::array<int, 2>> parent; // their parents on the island (-1: not here)
  std::vector<int> family;                // which family (index into surname)
  std::vector<std::string> surname;       // each family's surname
  std::vector<std::vector<Absent>> gone;  // relatives not on the island
  int n = 0;

  static uint32_t hash(uint32_t x) { x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16; return x; }

  void build(uint32_t seed, const std::vector<FamilyIn> &in) {
    n = int(in.size());
    partner.assign(size_t(n), -1);
    parent.assign(size_t(n), {-1, -1});
    gone.assign(size_t(n), {});
    uint32_t r = hash(seed * 0x2545F491u + 77u);
    auto rnd = [&]() { r = hash(r + 0x9E3779B9u); return float(r >> 8) * (1.f / 16777216.f); };
    auto sib = [&](int a, int b) {  // (a pair of siblings: their parents not here, the same ones)
      sibOf_.push_back({a, b});
    };
    sibOf_.clear(); crossSib_ = false;
    // each house: who lives there, oldest first
    std::vector<std::vector<int>> houses;
    {
      std::vector<int> ids;
      for (int i = 0; i < n; ++i) if (in[size_t(i)].house >= 0) ids.push_back(in[size_t(i)].house);
      std::sort(ids.begin(), ids.end()); ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
      for (int h : ids) {
        std::vector<int> v;
        for (int i = 0; i < n; ++i) if (in[size_t(i)].house == h) v.push_back(i);
        std::sort(v.begin(), v.end(), [&](int a, int b) { return in[size_t(a)].age > in[size_t(b)].age; });
        houses.push_back(v);
      }
    }
    std::vector<char> hasPartnerGone(size_t(n), 0);
    for (const auto &v : houses) {
      if (v.size() >= 2) {
        const int a = v[0], b = v[1];  // (a the older)
        const float da = in[size_t(a)].age - in[size_t(b)].age;
        const bool mixed = in[size_t(a)].woman != in[size_t(b)].woman;
        if (da >= 18.f && in[size_t(b)].age >= 17.f) {
          parent[size_t(b)][0] = a;  // a parent and their grown child; the other parent gone
        } else if (in[size_t(b)].age >= 20.f && da <= 14.f && (mixed ? rnd() < 0.85f : rnd() < 0.35f)) {
          partner[size_t(a)] = b; partner[size_t(b)] = a;
        } else {
          sib(a, b);
        }
        for (size_t k = 2; k < v.size(); ++k) {  // (a third: the couple's grown child, or a sibling)
          const int c = v[k];
          if (partner[size_t(a)] == b && in[size_t(b)].age - in[size_t(c)].age >= 18.f) { parent[size_t(c)] = {a, b}; }
          else sib(v[k - 1], c);
        }
      } else if (v.size() == 1 && in[size_t(v[0])].age >= 55.f && rnd() < 0.7f) {
        hasPartnerGone[size_t(v[0])] = 1;  // living alone, widowed
      }
    }
    // across houses in a village: a parent whose grown child moved out (into a couple's house, or alone)
    for (int c = 0; c < n; ++c) {
      if (parent[size_t(c)][0] >= 0 || in[size_t(c)].age > 45.f) continue;
      for (int p = 0; p < n; ++p) {
        if (p == c || in[size_t(p)].group != in[size_t(c)].group || in[size_t(p)].house == in[size_t(c)].house) continue;
        const float d = in[size_t(p)].age - in[size_t(c)].age;
        if (d < 20.f || d > 38.f || childrenOf(p).size() >= 2 || related(p, c) || rnd() > 0.35f) continue;
        // c and their siblings (all, through each other) are p's children: each must be young enough,
        // not already p's kin, nor married into p's family
        std::vector<int> kids{c};
        for (size_t k = 0; k < kids.size(); ++k)
          for (auto &[x, y] : sibOf_) {
            const int o = x == kids[k] ? y : y == kids[k] ? x : -1;
            if (o >= 0 && std::find(kids.begin(), kids.end(), o) == kids.end()) kids.push_back(o);
          }
        int q = partner[size_t(p)];
        bool fits = true;
        for (int k : kids) {
          const float dk = in[size_t(p)].age - in[size_t(k)].age;
          const int pk = partner[size_t(k)];
          if (dk < 17.f || dk > 45.f || parent[size_t(k)][0] >= 0 || related(p, k) || k == q || (pk >= 0 && (pk == p || pk == q || bloodKin(pk, p) || (q >= 0 && bloodKin(pk, q)))))
            fits = false;
          if (q >= 0 && in[size_t(q)].age - in[size_t(k)].age < 17.f) q = -1;
        }
        if (!fits) continue;
        for (int k : kids) parent[size_t(k)] = {p, q};
        break;
      }
    }
    // across villages: one pair of siblings, one of them married or moved into the other village
    for (int a = 0; a < n && !crossSib_; ++a)
      for (int b = a + 1; b < n; ++b) {
        if (in[size_t(a)].group == in[size_t(b)].group || std::fabs(in[size_t(a)].age - in[size_t(b)].age) > 12.f) continue;
        if (parent[size_t(a)][0] >= 0 || parent[size_t(b)][0] >= 0 || !siblingsOf(a).empty() || !siblingsOf(b).empty() || rnd() > 0.5f) continue;
        sib(a, b); crossSib_ = true; break;
      }
    // families: everyone joined by a tie, one surname each
    family.assign(size_t(n), -1);
    int nf = 0;
    for (int i = 0; i < n; ++i) {
      if (family[size_t(i)] >= 0) continue;
      std::vector<int> st{i};
      family[size_t(i)] = nf;
      while (!st.empty()) {
        const int x = st.back(); st.pop_back();
        for (int y = 0; y < n; ++y)
          if (family[size_t(y)] < 0 && directTie(x, y)) { family[size_t(y)] = nf; st.push_back(y); }
      }
      ++nf;
    }
    static const char *kSurnames[] = {"Lind", "Berg", "Holm", "Dahl", "Strand", "Moss", "Fenwick", "Ashby", "Thorne", "Hale", "Brook",
                                      "Marsh", "Wren", "Hollis", "Dunmore", "Fairley", "Bell", "Carrow", "Oakes", "Penn",
                                      "Vale", "Rowe", "Kerr", "Lowe", "Ford", "Hart", "Nash", "Crane", "Garrow", "Sorensen", "Pike", "Tarn", "Ellery"};
    constexpr int kS = int(sizeof kSurnames / sizeof *kSurnames);
    surname.clear();
    const int s0 = int(hash(seed * 31u + 5u) % uint32_t(kS));
    for (int f = 0; f < nf; ++f) surname.push_back(kSurnames[(s0 + f * 7) % kS]);  // (7 and 33 share no factor: all different, up to 33 families)
    // relatives not here: a late partner; parents long gone (or moved to the city) for those with none here
    static const char *kGoneW[] = {"Annika", "Brita", "Karin", "Lena", "Marit", "Solveig", "Edith", "Vera", "Astrid", "Ingrid"};
    static const char *kGoneM[] = {"Johan", "Gustav", "Henrik", "Lars", "Nils", "Sven", "Walter", "Oskar", "Harald", "Viktor"};
    std::vector<std::string> used;  // (no two absent relatives with the same name)
    auto pick = [&](bool woman, uint32_t h) {
      const char *const *l = woman ? kGoneW : kGoneM;
      for (uint32_t k = 0; k < 10u; ++k) {
        const std::string nm = l[(h + k) % 10u];
        if (std::find(used.begin(), used.end(), nm) == used.end()) { used.push_back(nm); return nm; }
      }
      return std::string(l[h % 10u]);
    };
    // the partner each lost (widowed, or a parent here without their child's other parent): once each
    std::vector<std::string> lost(static_cast<size_t>(n), std::string());
    for (int i = 0; i < n; ++i) {
      bool parentAlone = false;
      for (int c : childrenOf(i)) if (parent[size_t(c)][1] < 0) parentAlone = true;
      if ((hasPartnerGone[size_t(i)] || (parentAlone && partner[size_t(i)] < 0)) && lost[size_t(i)].empty()) {
        const uint32_t h = hash(seed * 0x51ED27u + uint32_t(i) * 7919u);
        lost[size_t(i)] = pick((h & 7u) ? !in[size_t(i)].woman : in[size_t(i)].woman, h >> 3);  // (mostly the other sex)
        gone[size_t(i)].push_back({kKinPartner, in[size_t(i)].age > 50.f || hasPartnerGone[size_t(i)] ? kGoneLate : kGoneAway, lost[size_t(i)]});
      }
    }
    for (int i = 0; i < n; ++i) {
      const int p = parent[size_t(i)][0];
      if (p >= 0 && parent[size_t(i)][1] < 0 && !lost[size_t(p)].empty())
        for (const Absent &g : std::vector<Absent>(gone[size_t(p)]))  // (where their parent's partner is: late, or in the city)
          if (g.kin == kKinPartner) { gone[size_t(i)].push_back({kKinParent, g.where, lost[size_t(p)]}); break; }
      const uint32_t h = hash(seed * 0x3B9AC9u + uint32_t(i) * 104729u);
      if (p < 0 && in[size_t(i)].age < 60.f && !(h & 0x30u)) gone[size_t(i)].push_back({kKinParent, kGoneAway, pick((h >> 8) & 1u, h >> 9)});
    }
    for (auto &[a, b] : sibOf_) {  // siblings share their absent parents
      auto has = [&](int i, const Absent &g) { for (const Absent &o : gone[size_t(i)]) if (o.kin == g.kin && o.name == g.name) return true; return false; };
      for (const Absent &g : std::vector<Absent>(gone[size_t(a)])) if (g.kin == kKinParent && !has(b, g)) gone[size_t(b)].push_back(g);
      for (const Absent &g : std::vector<Absent>(gone[size_t(b)])) if (g.kin == kKinParent && !has(a, g)) gone[size_t(a)].push_back(g);
    }
  }

  // A child born since (or one of the island's young, added after build): index i (= n, the next),
  // their parents here (-1: not one of the villagers, e.g. the player); in the family of either parent
  void addChild(int i, int pa, int pb) {
    if (i != n) return;
    ++n;
    partner.push_back(-1);
    parent.push_back({pa >= 0 && pa < i ? pa : -1, pb >= 0 && pb < i ? pb : -1});
    if (parent.back()[0] < 0) std::swap(parent.back()[0], parent.back()[1]);
    gone.push_back({});
    const int p = parent.back()[0];
    if (family.size() == size_t(i)) family.push_back(p >= 0 ? family[size_t(p)] : addSurname(uint32_t(i)));
  }
  // A newcomer from over the water (index i = n, the next): a family of their own with that surname, or
  // their partner's (partner: a villager already added, -1: none)
  void addNewcomer(int i, const std::string &sur, int partnerOf) {
    if (i != n) return;
    ++n;
    const bool two = partnerOf >= 0 && partnerOf < i;
    partner.push_back(two ? partnerOf : -1);
    if (two) partner[size_t(partnerOf)] = i;
    parent.push_back({-1, -1});
    gone.push_back({});
    if (family.size() == size_t(i)) {
      if (two) family.push_back(family[size_t(partnerOf)]);
      else { surname.push_back(sur); family.push_back(int(surname.size()) - 1); }
    }
  }
  // back to the first m (before re-adding the children: a load, a new game)
  // Villager i passed on that day: each of their kin has them as a relative gone (in order: told later)
  void passOn(int i, const std::string &name, int day) {
    if (i < 0 || i >= n) return;
    for (int j = 0; j < n; ++j) if (const int k = kin(j, i)) gone[size_t(j)].push_back({k, kGoneLate, name, day});
  }
  void forgetPassings() {  // (a load or a new game: passOn again from the save)
    for (auto &g : gone) g.erase(std::remove_if(g.begin(), g.end(), [](const Absent &x) { return x.day >= 0; }), g.end());
  }
  void truncate(int m) {
    if (m >= n || m < 0) return;
    n = m;
    partner.resize(size_t(m)); parent.resize(size_t(m)); gone.resize(size_t(m));
    if (family.size() > size_t(m)) family.resize(size_t(m));
    { int mx = 0; for (int f : family) mx = std::max(mx, f + 1); if (surname.size() > size_t(mx) && mx > 0) surname.resize(size_t(mx)); }  // (a surname a child alone had)
    for (int &q : partner) if (q >= m) q = -1;
    sibOf_.erase(std::remove_if(sibOf_.begin(), sibOf_.end(), [&](const std::pair<int, int> &e) { return e.first >= m || e.second >= m; }), sibOf_.end());
  }
  int addSurname(uint32_t h) { surname.push_back(surname.empty() ? std::string("Lund") : surname[size_t(hash(h) % uint32_t(surname.size()))]); return int(surname.size()) - 1; }

  // ---- asking ----
  bool directTie(int a, int b) const {
    if (a == b || a < 0 || b < 0 || a >= n || b >= n) return false;
    if (partner[size_t(a)] == b) return true;
    for (int k = 0; k < 2; ++k) if (parent[size_t(a)][k] == b || parent[size_t(b)][k] == a) return true;
    for (auto &[x, y] : sibOf_) if ((x == a && y == b) || (x == b && y == a)) return true;
    return false;
  }
  std::vector<int> childrenOf(int p) const {
    std::vector<int> v;
    for (int c = 0; c < n; ++c) if (parent[size_t(c)][0] == p || parent[size_t(c)][1] == p) v.push_back(c);
    return v;
  }
  std::vector<int> parentsOf(int c) const {
    std::vector<int> v;
    if (c < 0 || c >= n) return v;
    for (int k = 0; k < 2; ++k) if (parent[size_t(c)][k] >= 0) v.push_back(parent[size_t(c)][k]);
    return v;
  }
  std::vector<int> siblingsOf(int a) const {
    std::vector<int> v;
    if (a < 0 || a >= n) return v;
    for (auto &[x, y] : sibOf_) { if (x == a) v.push_back(y); if (y == a) v.push_back(x); }
    for (int p : parentsOf(a))  // (and those with a parent in common)
      for (int c : childrenOf(p)) if (c != a && std::find(v.begin(), v.end(), c) == v.end()) v.push_back(c);
    return v;
  }
  // What b is to a by blood (kKin, not partner or in-law; kKinNone: nothing they'd name)
  int bloodKin(int a, int b) const {
    if (a == b || a < 0 || b < 0 || a >= n || b >= n) return kKinNone;
    const std::vector<int> pa = parentsOf(a), pb = parentsOf(b);
    if (std::find(pa.begin(), pa.end(), b) != pa.end()) return kKinParent;
    if (std::find(pb.begin(), pb.end(), a) != pb.end()) return kKinChild;
    const std::vector<int> sa = siblingsOf(a);
    if (std::find(sa.begin(), sa.end(), b) != sa.end()) return kKinSibling;
    for (int p : pa) {
      const std::vector<int> gp = parentsOf(p);
      if (std::find(gp.begin(), gp.end(), b) != gp.end()) return kKinGrandparent;
      const std::vector<int> ps = siblingsOf(p);
      if (std::find(ps.begin(), ps.end(), b) != ps.end()) return kKinAunt;
      for (int s : ps) { const std::vector<int> cs = childrenOf(s); if (std::find(cs.begin(), cs.end(), b) != cs.end()) return kKinCousin; }
    }
    for (int p : pb) {
      const std::vector<int> gp = parentsOf(p);
      if (std::find(gp.begin(), gp.end(), a) != gp.end()) return kKinGrandchild;
      const std::vector<int> ps = siblingsOf(p);
      if (std::find(ps.begin(), ps.end(), a) != ps.end()) return kKinNiece;
    }
    return kKinNone;
  }
  // What b is to a (kKin; kKinNone: no relation they'd name). In-laws: your partner's parent, child
  // or sibling, or your parent's, child's or sibling's partner.
  int kin(int a, int b) const {
    if (a == b || a < 0 || b < 0 || a >= n || b >= n) return kKinNone;
    if (partner[size_t(a)] == b) return kKinPartner;
    if (const int k = bloodKin(a, b)) return k;
    auto close = [](int k) { return k == kKinParent || k == kKinChild || k == kKinSibling; };
    if (partner[size_t(a)] >= 0 && close(bloodKin(partner[size_t(a)], b))) return kKinInLaw;
    if (partner[size_t(b)] >= 0 && close(bloodKin(a, partner[size_t(b)]))) return kKinInLaw;
    return kKinNone;
  }
  // in the same family (any tie, through anyone)
  bool related(int a, int b) const {
    if (a == b || a < 0 || b < 0 || a >= n || b >= n) return false;
    return family.size() == size_t(n) ? family[size_t(a)] == family[size_t(b)] : directTie(a, b);
  }
  // blood kin, as far as cousins: no courting
  bool blood(int a, int b) const { return bloodKin(a, b) != kKinNone; }
  // everyone in a's family (a among them)
  std::vector<int> members(int a) const {
    std::vector<int> v;
    if (a < 0 || a >= n || family.size() != size_t(n)) return v;
    for (int i = 0; i < n; ++i) if (family[size_t(i)] == family[size_t(a)]) v.push_back(i);
    return v;
  }
  const std::string &surnameOf(int a) const { static const std::string none; return a >= 0 && a < n && family.size() == size_t(n) ? surname[size_t(family[size_t(a)])] : none; }
  // (test aid, PVC_LIST_FAMILY) everyone, their surname, their kin and who's absent
  void print(const std::vector<FamilyIn> &in) const {
    for (int i = 0; i < n && size_t(i) < in.size(); ++i) {
      printf("family: %-6s %s %2.0f h%-2d %-8s:", in[size_t(i)].name.c_str(), in[size_t(i)].woman ? "F" : "M", double(in[size_t(i)].age), in[size_t(i)].house, surnameOf(i).c_str());
      for (int j = 0; j < n; ++j) if (const int k = kin(i, j)) printf(" %s=%s", kKinWord[k], in[size_t(j)].name.c_str());
      for (const Absent &g : gone[size_t(i)]) printf(" [%s %s %s]", g.where ? "away" : "late", kKinWord[g.kin], g.name.c_str());
      printf("\n");
    }
  }

 private:
  std::vector<std::pair<int, int>> sibOf_;
  bool crossSib_ = false;
};
