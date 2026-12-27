// Parallel layered search.
// Breadth-first while nothing has to be thrown away, otherwise beam search; with a lower bound it is A* by
// layers. A game is one struct, see docs/CPP.md. The result does not depend on the number of threads.
#pragma once
#include "hash.h"
#include <thread>
#include <atomic>
#include <mutex>
#include <chrono>
#include <algorithm>
#include <functional>
#include <climits>
#include <sys/mman.h>

namespace nes {
struct Opt {
  int threads = 2;
  size_t width = 100000;
  int maxDepth = 1000;
  size_t memMB = 1500;
  std::string out = "search";
  int saveEvery = 20;
  bool resume = false;
  int log = 1;
  int stopAfter = 0;     // go on this many layers after the first goal
  std::vector<u16> seed; // known inputs after the prefix: that line is kept in every layer, whatever happens
};

static constexpr i64 DEAD = INT64_MIN;

inline std::vector<u16> loadInp(const char *p, int n = INT_MAX) {
  std::vector<u16> v;
  FILE *f = fopen(p, "r");
  if (!f) {
    perror(p);
    exit(1);
  }
  char l[256];
  while ((int)v.size() < n && fgets(l, 256, f)) {
    if (l[0] == '#' || l[0] == '\n')
      continue;
    int x = 0, y = 0;
    sscanf(l, "%x %x", &x, &y);
    v.push_back(x | y << 8);
  }
  fclose(f);
  return v;
}

inline void saveInp(const char *p, const std::vector<u16> &v) {
  FILE *f = fopen(p, "w");
  for (u16 b : v)
    fprintf(f, "%02x %02x\n", b & 255, b >> 8);
  fclose(f);
}

// What a game has to provide:
//
//   struct Game {
//     std::vector<u16> prefix;                  // inputs from power-on to the search start (pad1 | pad2 << 8)
//     int step;                                 // frames per decision (the input is held that long)
//     int inputs(const Nes &n, int depth, u16 *l);   // allowed inputs in this state, returns how many (max. 256)
//     i64 score(const Nes &n, int depth);       // larger = kept first, DEAD = drop
//     bool goal(const Nes &n, int depth);       // reached
//     H128 key(const Nes &n);                   // same key = same state, usually hash(n, mask)
//   };
//
// Optional:
//     int bucket(const Nes &n); int buckets();  // the beam gives every bucket its share of the width
//     int bound(const Nes &n);                  // at least this many more steps are needed (never too large!)
template <class G> struct Search {
  struct Cand {
    i64 sc;
    H128 k;
    u32 par;
    u16 in;
    u16 bk;
  };

  struct PathRec {
    u32 par;
    u16 in;
  };

  const Rom &rom;
  G &g;
  Opt o;
  std::vector<Nes *> M;
  State *ref;
  std::vector<std::vector<PathRec>> hist;
  std::vector<u8 *> arena;
  std::vector<size_t> arenaCap;
  std::vector<std::pair<int, size_t>> cur;
  int depth = 0;
  u64 frames = 0;
  bool exact = true;
  int best = INT_MAX;
  std::vector<std::vector<u16>> solutions;
  std::vector<std::atomic<u64>> seen;
  std::atomic<size_t> nseen{0};
  size_t cap = 1 << 20;
  bool replaying = false, resumed = false;
  u32 seedIdx = 0;
  bool seedOn = false;

  Search(const Rom &r, G &g_, Opt o_) : rom(r), g(g_), o(o_) {
    for (int i = 0; i < o.threads; i++)
      M.push_back(new Nes(r));
    if (posix_memalign((void **)&ref, 64, sizeof(State)))
      exit(1);
  }

  template <class F> void par(F f) {
    std::vector<std::thread> t;
    for (int i = 0; i < o.threads; i++)
      t.emplace_back(f, i);
    for (auto &x : t)
      x.join();
  }

  void mark(const H128 &k) {
    if (nseen > cap * 3 / 4)
      return;
    size_t p = k.b & (cap - 1);
    for (int w = 0; w < 16; w++, p = (p + 1) & (cap - 1)) {
      u64 e = 0;
      if (seen[p].compare_exchange_strong(e, k.a | 1)) {
        nseen++;
        return;
      }
      if (e == (k.a | 1))
        return;
    }
  }

  void step(Nes &n, u16 in) {
    for (int i = 0; i < g.step; i++)
      n.frame(in & 255, in >> 8);
  }

  std::vector<u16> path(int d, u32 idx, int last = -1) {
    std::vector<u16> v;
    if (last >= 0)
      for (int i = 0; i < g.step; i++)
        v.push_back(last);
    for (int k = d - 1; k >= 0; k--) {
      auto &h = hist[k][idx];
      for (int i = 0; i < g.step; i++)
        v.push_back(h.in);
      idx = h.par;
    }
    v.insert(v.end(), g.prefix.rbegin(), g.prefix.rend());
    std::reverse(v.begin(), v.end());
    return v;
  }

  void ckpt() {
    std::string p = o.out + ".ck";
    FILE *f = fopen((p + ".tmp").c_str(), "wb");
    int d = depth;
    fwrite(&d, 4, 1, f);
    for (auto &h : hist) {
      u64 n = h.size();
      fwrite(&n, 8, 1, f);
      fwrite(h.data(), sizeof(PathRec), n, f);
    }
    fclose(f);
    rename((p + ".tmp").c_str(), p.c_str());
  }

  bool restore() {
    FILE *f = fopen((o.out + ".ck").c_str(), "rb");
    if (!f)
      return false;
    int d;
    if (fread(&d, 4, 1, f) != 1)
      return false;
    hist.resize(d);
    for (auto &h : hist) {
      u64 n;
      if (fread(&n, 8, 1, f) != 1)
        return false;
      h.resize(n);
      if (fread(h.data(), sizeof(PathRec), n, f) != n)
        return false;
    }
    fclose(f);
    // states are rebuilt by replaying layer by layer
    replaying = true;
    for (depth = 0; depth < d; depth++)
      advance(hist[depth]);
    replaying = false;
    fprintf(stderr, "resumed at depth %d with %zu states\n", depth, cur.size());
    return true;
  }

  // make the states of the next layer: sorted by parent, each thread its own arena
  void advance(const std::vector<PathRec> &sel) {
    std::vector<u8 *> na(o.threads, nullptr);
    std::vector<size_t> nc(o.threads, 0);
    std::vector<std::pair<int, size_t>> nx(sel.size());
    std::atomic<size_t> at{0};
    std::vector<u64> fr(o.threads, 0);
    const size_t S = rom.stateSize;
    par([&](int t) {
      Nes &n = *M[t];
      size_t used = 0;
      u8 *a = nullptr;
      const size_t MAX = amax();
      a = (u8 *)mmap(nullptr, MAX, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1,
                     0);
      if (a == MAP_FAILED) {
        perror("mmap");
        exit(1);
      }
      for (;;) {
        size_t i = at.fetch_add(64);
        if (i >= sel.size())
          break;
        for (size_t j = i; j < std::min(i + 64, sel.size()); j++) {
          loadPacked(n, arena[cur[sel[j].par].first] + cur[sel[j].par].second, *ref);
          step(n, sel[j].in);
          fr[t] += g.step;
          if (replaying)
            mark(g.key(n));
          nx[j] = {t, used};
          used += pack(a + used, n, *ref, S);
        }
      }
      na[t] = a;
      nc[t] = used;
    });
    for (auto p : arena)
      munmap(p, amax());
    arena = na;
    arenaCap = nc;
    cur.swap(nx);
    for (u64 x : fr)
      frames += x;
  }

  size_t amax() const { return ((o.memMB * 1000000 + ((size_t)64 << 20)) >> 12) << 12; }

  size_t mem() const {
    size_t k = 0;
    for (size_t x : arenaCap)
      k += x;
    return k;
  }

  int run() {
    using C = std::chrono::steady_clock;
    auto t0 = C::now();
    auto el = [&] { return std::chrono::duration<double>(C::now() - t0).count(); };
    auto cpu = [] {
      timespec q;
      clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &q);
      return q.tv_sec + q.tv_nsec * 1e-9;
    };
    Nes &n = *M[0];
    n.power();
    for (u16 i : g.prefix)
      n.frame(i & 255, i >> 8);
    n.save(*ref);
    u8 *a = (u8 *)mmap(nullptr, amax(), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE,
                       -1, 0);
    size_t z = pack(a, n, *ref, rom.stateSize);
    arena = {a};
    arenaCap = {z};
    cur = {{0, 0}};
    // every key seen so far (64 bits of it), so that a state reached again later is dropped
    while (cap * 8 * 2 <= o.memMB * 1000000 / 4)
      cap *= 2;
    seen = std::vector<std::atomic<u64>>(cap);
    if (o.resume)
      resumed = restore();
    for (; depth < o.maxDepth && !cur.empty();) {
      const size_t NS = 64;
      std::vector<std::vector<Cand>> cand(o.threads * NS);
      std::atomic<size_t> at{0};
      std::vector<u64> fr(o.threads, 0), du(o.threads, 0);
      std::mutex mu;
      std::vector<std::pair<u32, u16>> goals;
      if (depth == 0)
        seedOn = !o.seed.empty();
      else if (resumed) {
        u32 x = 0;
        bool ok = !o.seed.empty();
        for (int d = 0; d < depth && ok; d++) {
          auto &h = hist[d];
          size_t i = 0;
          while (i < h.size() &&
                 !(h[i].par == x && d * g.step < (int)o.seed.size() && h[i].in == o.seed[d * g.step]))
            i++;
          ok = i < h.size();
          x = i;
        }
        seedOn = ok;
        seedIdx = x;
      }
      resumed = false;
      if (seedOn && depth * g.step >= (int)o.seed.size())
        seedOn = false;
      const u16 sin = seedOn ? o.seed[depth * g.step] : 0;
      H128 sk{0, 0};
      bool sGot = false;
      const size_t S = rom.stateSize;
      par([&](int t) {
        Nes &n = *M[t];
        static thread_local State *mid = nullptr;
        if (!mid && posix_memalign((void **)&mid, 64, sizeof(State)))
          exit(1);
        u16 list[256];
        for (;;) {
          size_t i = at.fetch_add(32);
          if (i >= cur.size())
            break;
          for (size_t j = i; j < std::min(i + 32, cur.size()); j++) {
            const u8 *src = arena[cur[j].first] + cur[j].second;
            loadPacked(n, src, *ref);
            int k = g.inputs(n, depth, list);
            const bool sd = seedOn && j == seedIdx;
            if (sd) {
              int q = 0;
              while (q < k && list[q] != sin)
                q++;
              if (q == k)
                list[k++] = sin;
              else
                std::swap(list[0], list[q]);
            }
            const bool polled = n.toPoll();
            if (polled)
              n.save(*mid);
            else if (g.step == 1 && k > 1) {
              if (sd)
                list[0] = sin;
              k = 1;
            } // pads not read in this frame: one input is enough
            for (int q = 0; q < k; q++) {
              if (polled) {
                if (q)
                  n.load(*mid);
                n.finish(list[q] & 255, list[q] >> 8);
              } else if (q) {
                loadPacked(n, src, *ref);
                n.frame(0);
              }
              for (int i = 1; i < g.step; i++)
                n.frame(list[q] & 255, list[q] >> 8);
              fr[t] += g.step;
              Cand c;
              c.par = j;
              c.in = list[q];
              if (g.goal(n, depth + 1)) {
                std::lock_guard<std::mutex> l(mu);
                goals.push_back({c.par, c.in});
                continue;
              }
              const bool sc_ = sd && list[q] == sin;
              c.sc = g.score(n, depth + 1);
              if (c.sc == DEAD) {
                if (!sc_)
                  continue;
                c.sc = 0;
              }
              if constexpr (requires { g.bound(n); })
                if (best != INT_MAX || o.maxDepth != INT_MAX) {
                  const int b = depth + 1 + g.bound(n);
                  if (b > o.maxDepth || (best != INT_MAX && b > best + o.stopAfter))
                    continue;
                }
              c.bk = 0;
              if constexpr (requires { g.bucket(n); })
                c.bk = g.bucket(n);
              c.k = g.key(n);
              if (sc_) {
                std::lock_guard<std::mutex> l(mu);
                c.k.a ^= 0x5EED5EED5EED5EEDull;
                sk = c.k;
                sGot = true; // own key: the seed line must not be merged with a state that only looks the
                             // same (hidden enemies, random number)
                cand[t * NS + (c.k.b >> 58)].push_back(c);
                continue;
              }
              u64 h = c.k.a | 1;
              size_t p = c.k.b & (cap - 1);
              bool old = false;
              for (int w = 0; w < 16; w++, p = (p + 1) & (cap - 1)) {
                const u64 v = seen[p].load(std::memory_order_relaxed);
                if (!v)
                  break;
                if (v == h) {
                  old = true;
                  break;
                }
              }
              if (old) {
                du[t]++;
                continue;
              }
              cand[t * NS + (c.k.b >> 58)].push_back(c);
            }
          }
        }
      });
      if (!goals.empty()) {
        std::sort(goals.begin(), goals.end());
        for (auto &q : goals) {
          auto v = path(depth, q.first, q.second);
          if (solutions.size() < 1000)
            solutions.push_back(v);
        }
        if (best == INT_MAX) {
          best = depth + 1;
          saveInp((o.out + ".best.inp").c_str(), solutions[0]);
          fprintf(stderr, "GOAL at depth %d (%zu frames from power-on), %zu ways -> %s.best.inp%s\n", best,
                  solutions[0].size(), goals.size(), o.out.c_str(),
                  exact ? " ; nothing was thrown away: shortest possible for this alphabet, start and key"
                        : "");
        }
      }
      if (best != INT_MAX && depth + 1 >= best + o.stopAfter)
        break;
      // merge equal keys: best score, then smallest (parent, input), so the result does not depend on threads
      std::vector<std::vector<Cand>> uq(NS);
      at = 0;
      std::atomic<u64> dd{0};
      auto better = [](const Cand &x, const Cand &y) {
        return x.sc != y.sc ? x.sc > y.sc : x.par != y.par ? x.par < y.par : x.in < y.in;
      };
      par([&](int) {
        for (;;) {
          size_t h = at++;
          if (h >= NS)
            break;
          auto &u = uq[h];
          for (int t = 0; t < o.threads; t++) {
            auto &c = cand[t * NS + h];
            u.insert(u.end(), c.begin(), c.end());
            std::vector<Cand>().swap(c);
          }
          std::sort(u.begin(), u.end(), [&](const Cand &x, const Cand &y) {
            return x.k.a != y.k.a ? x.k.a < y.k.a : x.k.b != y.k.b ? x.k.b < y.k.b : better(x, y);
          });
          size_t w = 0;
          for (size_t i = 0; i < u.size(); i++)
            if (!w || !(u[i].k == u[w - 1].k))
              u[w++] = u[i];
          dd += u.size() - w;
          u.resize(w);
        }
      });
      std::vector<Cand> all;
      Cand sBest{};
      {
        size_t k = 0;
        for (auto &u : uq)
          k += u.size();
        all.reserve(k);
        for (auto &u : uq) {
          all.insert(all.end(), u.begin(), u.end());
          std::vector<Cand>().swap(u);
        }
      }
      const size_t uniq = all.size();
      if (sGot)
        for (auto &c : all)
          if (c.k == sk)
            sBest = c;
      size_t rank = 0;
      if (sGot)
        for (auto &c : all)
          rank += c.sc > sBest.sc;
      size_t W = o.width;
      if (size_t m = mem()) {
        const size_t per = m / cur.size() + 1, lim = o.memMB * 1000000 / 2 / per;
        if (W > lim)
          W = lim;
      }
      if (all.size() > W) {
        exact = false;
        std::vector<Cand> keep;
        if constexpr (requires(const Nes &q) { g.bucket(q); }) {
          std::sort(all.begin(), all.end(), better);
          const size_t quota = std::max<size_t>(1, W / std::max(1, g.buckets()));
          std::vector<size_t> cnt(65536, 0);
          std::vector<Cand> rest;
          for (auto &c : all)
            if (cnt[c.bk]++ < quota && keep.size() < W)
              keep.push_back(c);
            else
              rest.push_back(c);
          for (auto &c : rest) {
            if (keep.size() >= W)
              break;
            keep.push_back(c);
          }
          all.swap(keep);
        } else {
          std::nth_element(all.begin(), all.begin() + W, all.end(), better);
          all.resize(W);
        }
      }
      if (sGot) {
        bool in = false;
        for (auto &c : all)
          if (c.k == sk)
            in = true;
        if (!in)
          all.push_back(sBest);
      }
      i64 bs = DEAD;
      u32 bi = 0;
      std::sort(all.begin(), all.end(),
                [](const Cand &x, const Cand &y) { return x.par != y.par ? x.par < y.par : x.in < y.in; });
      std::vector<PathRec> sel(all.size());
      for (size_t i = 0; i < all.size(); i++) {
        if (sGot && all[i].k == sk)
          seedIdx = i;
        sel[i] = {all[i].par, all[i].in};
        if (all[i].sc > bs) {
          bs = all[i].sc;
          bi = i;
        }
        mark(all[i].k);
      }
      u64 f = 0, d = dd;
      for (int t = 0; t < o.threads; t++) {
        f += fr[t];
        d += du[t];
      }
      frames += f;
      seedOn = sGot;
      advance(sel);
      hist.push_back(std::move(sel));
      depth++;
      if (o.log && (depth % o.log == 0)) {
        if (sGot)
          fprintf(stderr, "seed rank %zu score %lld  ", rank, (long long)sBest.sc);
        fprintf(stderr,
                "d %d  states %zu of %zu  duplicates %llu  best score %lld  %.1f MB  %.0f k frames/s (%.0f k "
                "per CPU second)  %.0f s%s\n",
                depth, cur.size(), uniq, (unsigned long long)d, (long long)bs, mem() / 1e6,
                frames / el() / 1e3, frames / cpu() / 1e3, el(), exact ? "  exact" : "");
      }
      if (o.saveEvery && depth % o.saveEvery == 0) {
        ckpt();
        if (!cur.empty())
          saveInp((o.out + ".lead.inp").c_str(), path(depth, bi));
      }
    }
    if (best == INT_MAX)
      fprintf(stderr, "no goal up to depth %d%s\n", depth,
              exact && cur.empty() ? " (complete: every reachable state was tried)" : "");
    return best;
  }
};

template <class G> int search(const Rom &r, G &g, Opt o) {
  Search<G> s(r, g, o);
  return s.run();
}

inline Opt options(int c, char **a, int i) {
  Opt o;
  for (; i < c; i++) {
    std::string s = a[i];
    auto v = [&](const char *k) { return s.rfind(k, 0) == 0 ? a[i] + strlen(k) : nullptr; };
    if (auto p = v("t="))
      o.threads = atoi(p);
    else if (auto p = v("w="))
      o.width = atof(p);
    else if (auto p = v("d="))
      o.maxDepth = atoi(p);
    else if (auto p = v("mem="))
      o.memMB = atoi(p);
    else if (auto p = v("out="))
      o.out = p;
    else if (auto p = v("save="))
      o.saveEvery = atoi(p);
    else if (auto p = v("more="))
      o.stopAfter = atoi(p);
    else if (auto p = v("log="))
      o.log = atoi(p);
    else if (auto p = v("seed="))
      o.seed = loadInp(p);
    else if (s == "resume")
      o.resume = true;
    else {
      fprintf(stderr, "option? %s (t= w= d= mem= out= save= more= log= resume)\n", a[i]);
      exit(1);
    }
  }
  return o;
}
} // namespace nes
