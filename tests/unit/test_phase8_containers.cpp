/**
 * @file test_phase8_containers.cpp
 * @brief Phase 8 tests for Clause 24 containers (deque, forward_list, list, map, set, unordered_map, unordered_set,
 * queue, stack, flat_map, flat_set, vector).
 * @verifies REQ-CPP23-24-02
 */

#include <deque>
#include <flat_map>
#include <flat_set>
#include <forward_list>
#include <list>
#include <map>
#include <queue>
#include <set>
#include <stack>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <version>

int main()
{
    std::vector<int> src = { 3, 1, 4, 1, 5 };
    std::vector<int> v(std::from_range, src);
    v.append_range(std::vector<int> { 9, 2 });
    if (v.size() != 7 || v[5] != 9 || v[6] != 2) {
        return 1;
    }

    std::vector<bool> vb;
    vb.push_back(true);
    vb.push_back(false);
    vb[1].flip();
    if (!vb[0] || !vb[1]) {
        return 2;
    }

    std::deque<int> dq(std::from_range, src);
    dq.push_front(7);
    dq.push_back(8);
    if (dq.front() != 7 || dq.back() != 8 || dq.size() != 7) {
        return 3;
    }
    dq.pop_front();
    dq.pop_back();
    if (std::erase(dq, 1) != 2 || dq.size() != 3) {
        return 4;
    }

    std::forward_list<int> fl(std::from_range, src);
    fl.sort();
    fl.reverse();
    if (fl.front() != 5) {
        return 5;
    }
    if (std::erase(fl, 1) != 2) {
        return 6;
    }

    std::list<int> lst(std::from_range, src);
    lst.sort();
    if (lst.front() != 1 || lst.back() != 5) {
        return 7;
    }
    lst.pop_front();
    lst.pop_back();
    if (lst.size() != 3) {
        return 8;
    }

    std::map<int, int> m;
    m[3] = 30;
    m[1] = 10;
    m[2] = 20;
    m.insert_or_assign(2, 200);
    m.try_emplace(2, 999);
    if (m.size() != 3 || !m.contains(2) || m.at(2) != 200) {
        return 9;
    }
    int prevKey = -1;
    for (const auto& kv : m) {
        if (kv.first <= prevKey) {
            return 10;
        }
        prevKey = kv.first;
    }
    if (m.erase(2) != 1 || m.contains(2)) {
        return 11;
    }

    std::multimap<int, int> mm;
    mm.insert({ 1, 10 });
    mm.insert({ 1, 20 });
    if (mm.count(1) != 2) {
        return 12;
    }

    std::set<int> s(std::from_range, src);
    if (s.size() != 4 || !s.contains(4) || s.contains(99)) {
        return 13;
    }
    s.erase(4);
    if (s.contains(4)) {
        return 14;
    }

    std::multiset<int> ms = { 2, 2, 3 };
    if (ms.count(2) != 2) {
        return 15;
    }

    std::unordered_map<std::string, int> um;
    um["alpha"] = 1;
    um["beta"]  = 2;
    um.insert_or_assign("beta", 22);
    if (um.size() != 2 || !um.contains("alpha") || um.at("beta") != 22) {
        return 16;
    }
    if (um.erase("alpha") != 1 || um.contains("alpha")) {
        return 17;
    }

    std::unordered_set<int> us(std::from_range, src);
    if (us.size() != 4 || !us.contains(5)) {
        return 18;
    }

    std::queue<int> q(std::from_range, src);
    if (q.front() != 3 || q.back() != 5) {
        return 19;
    }
    q.pop();
    if (q.front() != 1) {
        return 20;
    }

    std::priority_queue<int> pq(std::from_range, src);
    if (pq.top() != 5) {
        return 21;
    }
    pq.pop();
    if (pq.top() != 4) {
        return 22;
    }

    std::stack<int> stk(std::from_range, src);
    if (stk.top() != 5) {
        return 23;
    }
    stk.pop();
    if (stk.top() != 1) {
        return 24;
    }

    std::flat_map<int, int> fm = { { 10, 100 }, { 5, 50 }, { 20, 200 } };
    if (fm.size() != 3 || fm.keys()[0] != 5 || fm.at(10) != 100) {
        return 25;
    }
    fm.erase(10);
    if (fm.contains(10)) {
        return 26;
    }

    std::flat_set<int> fs(std::from_range, src);
    if (fs.size() != 4 || !fs.contains(3) || fs.contains(99)) {
        return 27;
    }
    fs.erase(3);
    if (fs.contains(3)) {
        return 28;
    }

    return 0;
}
