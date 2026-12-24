// The source files the benchmark's coding tests give the model to rewrite, edit and
// test: a C++ header, a C# file and a JavaScript module of about a hundred lines each;
// the prose tests' paragraph, and the coding tasks of the tests at once with different requests.

#include "Benchmark.h"

namespace nibbler::BenchmarkSamples {

const char* cpp()
{
    return R"sample(#pragma once
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <map>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace search {

struct Hit {
    std::size_t doc_id;
    double score;
};

class TextIndex {
public:
    std::size_t add_document(std::string_view text) {
        std::unique_lock lock(mutex_);
        const std::size_t id = doc_lengths_.size();
        std::size_t length = 0;
        for (const auto& token : tokenize(text)) {
            ++postings_[token][id];
            ++length;
        }
        doc_lengths_.push_back(length);
        total_length_ += length;
        return id;
    }

    std::vector<Hit> search(std::string_view query, std::size_t limit = 10) const {
        std::shared_lock lock(mutex_);
        std::unordered_map<std::size_t, double> scores;
        const double avg_length = doc_lengths_.empty() ? 0.0 : double(total_length_) / double(doc_lengths_.size());
        for (const auto& token : unique_tokens(query)) {
            const auto it = postings_.find(token);
            if (it == postings_.end()) continue;
            const double idf = inverse_frequency(it->second.size());
            for (const auto& [doc, count] : it->second) {
                const double tf = double(count);
                const double norm = 1.0 - b_ + b_ * double(doc_lengths_[doc]) / avg_length;
                scores[doc] += idf * (tf * (k1_ + 1.0)) / (tf + k1_ * norm);
            }
        }
        std::vector<Hit> hits;
        hits.reserve(scores.size());
        for (const auto& [doc, score] : scores) hits.push_back({doc, score});
        std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) {
            return a.score != b.score ? a.score > b.score : a.doc_id < b.doc_id;
        });
        if (hits.size() > limit) hits.resize(limit);
        return hits;
    }

    std::size_t document_count() const {
        std::shared_lock lock(mutex_);
        return doc_lengths_.size();
    }

private:
    static std::vector<std::string> tokenize(std::string_view text) {
        std::vector<std::string> tokens;
        std::string current;
        for (const char c : text) {
            if (std::isalnum(static_cast<unsigned char>(c))) {
                current.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
            } else if (!current.empty()) {
                tokens.push_back(std::move(current));
                current.clear();
            }
        }
        if (!current.empty()) tokens.push_back(std::move(current));
        return tokens;
    }

    static std::vector<std::string> unique_tokens(std::string_view text) {
        auto tokens = tokenize(text);
        std::sort(tokens.begin(), tokens.end());
        tokens.erase(std::unique(tokens.begin(), tokens.end()), tokens.end());
        return tokens;
    }

    double inverse_frequency(std::size_t docs_with_term) const {
        const double n = double(doc_lengths_.size());
        return std::log(1.0 + (n - double(docs_with_term) + 0.5) / (double(docs_with_term) + 0.5));
    }

    mutable std::shared_mutex mutex_;
    std::unordered_map<std::string, std::map<std::size_t, std::size_t>> postings_;
    std::vector<std::size_t> doc_lengths_;
    std::size_t total_length_ = 0;
    double k1_ = 1.2;
    double b_ = 0.75;
};

}  // namespace search)sample";
}

const char* csharp()
{
    return R"sample(using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;

namespace Shop.Orders
{
    public enum OrderStatus { Draft, Submitted, Paid, Shipped, Cancelled }

    public sealed record OrderLine(string Sku, int Quantity, decimal UnitPrice)
    {
        public decimal Total => Quantity * UnitPrice;
    }

    public sealed class Order
    {
        public Guid Id { get; } = Guid.NewGuid();
        public string CustomerId { get; }
        public List<OrderLine> Lines { get; } = new();
        public OrderStatus Status { get; private set; } = OrderStatus.Draft;
        public DateTime CreatedUtc { get; } = DateTime.UtcNow;

        public Order(string customerId)
        {
            if (string.IsNullOrWhiteSpace(customerId))
                throw new ArgumentException("Customer id is required.", nameof(customerId));
            CustomerId = customerId;
        }

        public decimal Subtotal => Lines.Sum(l => l.Total);

        public void AddLine(string sku, int quantity, decimal unitPrice)
        {
            if (Status != OrderStatus.Draft) throw new InvalidOperationException("Only draft orders can change.");
            if (quantity <= 0) throw new ArgumentOutOfRangeException(nameof(quantity));
            if (unitPrice < 0) throw new ArgumentOutOfRangeException(nameof(unitPrice));
            var existing = Lines.FindIndex(l => l.Sku == sku);
            if (existing >= 0)
                Lines[existing] = Lines[existing] with { Quantity = Lines[existing].Quantity + quantity };
            else
                Lines.Add(new OrderLine(sku, quantity, unitPrice));
        }

        public void Submit()
        {
            if (Status != OrderStatus.Draft) throw new InvalidOperationException("Order was already submitted.");
            if (Lines.Count == 0) throw new InvalidOperationException("An order needs at least one line.");
            Status = OrderStatus.Submitted;
        }

        public void MarkPaid() => Transition(OrderStatus.Submitted, OrderStatus.Paid);
        public void MarkShipped() => Transition(OrderStatus.Paid, OrderStatus.Shipped);

        public void Cancel()
        {
            if (Status is OrderStatus.Shipped or OrderStatus.Cancelled)
                throw new InvalidOperationException($"Cannot cancel an order that is {Status}.");
            Status = OrderStatus.Cancelled;
        }

        private void Transition(OrderStatus from, OrderStatus to)
        {
            if (Status != from) throw new InvalidOperationException($"Expected {from}, but the order is {Status}.");
            Status = to;
        }
    }

    public interface IOrderRepository
    {
        Task<Order?> GetAsync(Guid id, CancellationToken ct = default);
        Task SaveAsync(Order order, CancellationToken ct = default);
    }

    public sealed class DiscountPolicy
    {
        public decimal BulkThreshold { get; init; } = 500m;
        public decimal BulkRate { get; init; } = 0.05m;
        public decimal LoyaltyRate { get; init; } = 0.02m;

        public decimal DiscountFor(Order order, bool loyalCustomer)
        {
            var rate = 0m;
            if (order.Subtotal >= BulkThreshold) rate += BulkRate;
            if (loyalCustomer) rate += LoyaltyRate;
            return Math.Round(order.Subtotal * rate, 2, MidpointRounding.AwayFromZero);
        }
    }

    public sealed class OrderService
    {
        private readonly IOrderRepository _repository;
        private readonly DiscountPolicy _discounts;

        public OrderService(IOrderRepository repository, DiscountPolicy discounts)
        {
            _repository = repository ?? throw new ArgumentNullException(nameof(repository));
            _discounts = discounts ?? throw new ArgumentNullException(nameof(discounts));
        }

        public async Task<decimal> SubmitAsync(Guid orderId, bool loyalCustomer, CancellationToken ct = default)
        {
            var order = await _repository.GetAsync(orderId, ct) ?? throw new KeyNotFoundException($"Order {orderId} not found.");
            order.Submit();
            await _repository.SaveAsync(order, ct);
            return order.Subtotal - _discounts.DiscountFor(order, loyalCustomer);
        }
    }
})sample";
}

const char* javascript()
{
    return R"sample(// inventory.js - stock levels and short-lived reservations for an online shop.
import { EventEmitter } from 'node:events';
import { randomUUID } from 'node:crypto';

export class InventoryError extends Error {
  constructor(message, code) {
    super(message);
    this.name = 'InventoryError';
    this.code = code;
  }
}

export class Inventory extends EventEmitter {
  #stock = new Map();          // sku -> units on hand
  #reservations = new Map();   // id -> { sku, quantity, expiresAt }
  #clock;
  #ttlMs;

  constructor({ clock = () => Date.now(), reservationTtlMs = 15 * 60 * 1000 } = {}) {
    super();
    this.#clock = clock;
    this.#ttlMs = reservationTtlMs;
  }

  addStock(sku, quantity) {
    Inventory.#checkSku(sku);
    Inventory.#checkQuantity(quantity);
    const total = (this.#stock.get(sku) ?? 0) + quantity;
    this.#stock.set(sku, total);
    this.emit('stock', { sku, total });
    return total;
  }

  available(sku) {
    this.#expireReservations();
    const onHand = this.#stock.get(sku) ?? 0;
    let reserved = 0;
    for (const r of this.#reservations.values()) {
      if (r.sku === sku) reserved += r.quantity;
    }
    return onHand - reserved;
  }

  reserve(sku, quantity) {
    Inventory.#checkSku(sku);
    Inventory.#checkQuantity(quantity);
    const free = this.available(sku);
    if (free < quantity) {
      throw new InventoryError(`Only ${free} of ${sku} available, ${quantity} requested.`, 'INSUFFICIENT_STOCK');
    }
    const id = randomUUID();
    const expiresAt = this.#clock() + this.#ttlMs;
    this.#reservations.set(id, { sku, quantity, expiresAt });
    this.emit('reserved', { id, sku, quantity, expiresAt });
    return id;
  }

  release(id) {
    const r = this.#reservations.get(id);
    if (!r) return false;
    this.#reservations.delete(id);
    this.emit('released', { id, sku: r.sku, quantity: r.quantity });
    return true;
  }

  commit(id) {
    this.#expireReservations();
    const r = this.#reservations.get(id);
    if (!r) throw new InventoryError(`Reservation ${id} does not exist or has expired.`, 'UNKNOWN_RESERVATION');
    this.#reservations.delete(id);
    const left = (this.#stock.get(r.sku) ?? 0) - r.quantity;
    this.#stock.set(r.sku, left);
    this.emit('committed', { id, sku: r.sku, quantity: r.quantity, left });
    return left;
  }

  snapshot() {
    this.#expireReservations();
    return [...this.#stock.keys()].sort().map((sku) => ({
      sku,
      onHand: this.#stock.get(sku),
      available: this.available(sku),
    }));
  }

  #expireReservations() {
    const now = this.#clock();
    for (const [id, r] of this.#reservations) {
      if (r.expiresAt <= now) {
        this.#reservations.delete(id);
        this.emit('expired', { id, sku: r.sku, quantity: r.quantity });
      }
    }
  }

  static #checkSku(sku) {
    if (typeof sku !== 'string' || !/^[A-Z0-9-]{3,32}$/.test(sku)) {
      throw new InventoryError(`Invalid SKU: ${String(sku)}.`, 'INVALID_SKU');
    }
  }

  static #checkQuantity(quantity) {
    if (!Number.isInteger(quantity) || quantity <= 0) {
      throw new InventoryError(`Quantity must be a positive integer, got ${quantity}.`, 'INVALID_QUANTITY');
    }
  }
}

export async function loadInventory(store, options) {
  const inventory = new Inventory(options);
  const rows = await store.readAll();
  for (const { sku, quantity } of rows) {
    if (quantity > 0) inventory.addStock(sku, quantity);
  }
  return inventory;
}

export async function saveInventory(store, inventory, { signal } = {}) {
  const rows = inventory.snapshot().map(({ sku, onHand }) => ({ sku, quantity: onHand }));
  signal?.throwIfAborted();
  await store.writeAll(rows, { signal });
  return rows.length;
})sample";
}

// The paragraph the prose tests rewrite and translate: the text of tools/prosebench.py in
// the Nibbler server's repository, as it is there.
const char* proseSource()
{
    return R"sample(The harbour town woke slowly that morning. Fog lay over the water like a sheet left on a bed, and the
fishing boats, which should have been out an hour before, still knocked against the pier. Marta walked down the
hill with her hands in her coat pockets, past the bakery where the windows were already steamed, past the closed
chandlery and the bench where old Pieter sat every day unless it rained. He was not there. She noticed it the way
you notice a clock that has stopped: not at once, but with a growing sense that something in the room is wrong.
At the end of the pier the harbour master stood with a cup of coffee that had gone cold in his hand. He told her the
radio had been silent since midnight, that the lighthouse on the point had not answered, and that nobody wanted
to be the first to take a boat out into fog that thick. Marta looked at the water. She had grown up on it, and she
knew its moods better than she knew most people's. This was not a storm fog. It was the still, patient kind that
could sit for days. She asked who had the keys to the lighthouse launch. The harbour master looked at her for a
long moment, then reached into his pocket. By the time the bakery opened its doors the launch was halfway across
the bay, its small engine loud in the quiet, and the town had begun to gather on the pier to watch it go.)sample";
}

// The tests at once with different requests: 32 coding tasks, one a line, each a class
// and a few tests as the C# new code request asks, in ten languages. Request i of a test
// sends line i; the Nibbler server's tools/appbench.py reads the same lines.
const char* atOnceTasks()
{
    return R"sample(Write a Go package: a thread-safe LRU cache with a fixed capacity, Get, Put, Delete and an eviction callback. Include doc comments, then a few table-driven tests.
Write a Rust struct: a token-bucket rate limiter that can be shared between threads (Arc, Mutex), its clock behind a trait. Include doc comments, then a few #[test] unit tests.
Write a TypeScript class: a trie for autocompletion with insert, remove, hasPrefix and the k most frequent completions of a prefix. Include TSDoc comments, then a few Vitest tests.
Write a Python 3.12 class: an interval tree of closed intervals that finds all intervals overlapping a point or a range. Include docstrings and type hints, then a few pytest tests.
Write a Java 21 class: a bounded blocking queue on a ReentrantLock and two Conditions, with put, take and offer with a timeout. Include Javadoc comments, then a few JUnit 5 tests.
Write a Kotlin class: a circuit breaker with closed, open and half-open states, a failure threshold and a cool-down on an injected clock. Include KDoc comments, then a few kotlin.test tests.
Write a header-only C++20 class template: a fixed-size object pool that hands out std::unique_ptr whose deleter returns the object to the pool. Include doc comments, then a few GoogleTest tests.
Write a C# 12 class: a scheduler that runs each job at its due time on a TimeProvider, ordered by a PriorityQueue, with cancellation. Include XML doc comments, then a few xUnit tests.
Write an ES2023 JavaScript module for Node 22: an event emitter with on, once, off and wildcard listeners that reports a listener's error instead of throwing it. Include JSDoc comments, then a few node:test tests.
Write a Swift struct: a generic ring buffer with append, popFirst, a subscript and Sequence conformance that grows when full. Include doc comments, then a few XCTest tests.
Write a Go package: a consistent-hash ring with virtual nodes, adding and removing nodes and finding the node for a key. Include doc comments, then a few table-driven tests.
Write a Rust module: Dijkstra's shortest paths over a weighted directed graph in adjacency lists, with a binary heap and the path back. Include doc comments, then a few #[test] unit tests.
Write a TypeScript class: a wrapper around fetch that retries with exponential backoff and jitter, honours an AbortSignal and times out. Include TSDoc comments, then a few Vitest tests with a mocked fetch.
Write a Python 3.12 class: a sliding-window rate limiter per client id, with a pluggable clock and a method that says how long to wait. Include docstrings and type hints, then a few pytest tests.
Write a Java 21 class: a thread-safe LFU cache with O(1) get and put that evicts the least frequently used key, the oldest among ties. Include Javadoc comments, then a few JUnit 5 tests.
Write a header-only C++20 class: a union-find (disjoint set) with path compression, union by rank and a count of the components. Include doc comments, then a few GoogleTest tests.
Write a C# 12 class: an in-memory key-value store with nested transactions (Begin, Commit, Rollback) that is safe for many threads. Include XML doc comments, then a few xUnit tests.
Write an ES2023 JavaScript module for Node 22: a promise pool that runs async tasks at most n at a time and returns their results in order. Include JSDoc comments, then a few node:test tests.
Write a Kotlin class: a sparse matrix in compressed sparse row form with get, set, multiplication by a vector and a transpose. Include KDoc comments, then a few kotlin.test tests.
Write a Go package: a Bloom filter sized from the expected count and false-positive rate, with Add, Test and the union of two filters. Include doc comments, then a few table-driven tests.
Write a Rust struct: a skip list map from i64 keys to generic values with insert, get, remove and an iterator in key order. Include doc comments, then a few #[test] unit tests.
Write a TypeScript class: an undo/redo history for a text editor that merges consecutive typing into one step and caps its length. Include TSDoc comments, then a few Vitest tests.
Write a Python 3.12 class: a CSV reader that handles quoted fields and embedded newlines and checks each row against a typed schema. Include docstrings and type hints, then a few pytest tests.
Write a Java 21 class: a parser for five-field cron expressions that computes the next run after a given time. Include Javadoc comments, then a few JUnit 5 tests.
Write a header-only C++20 class: a thread pool with a multi-producer work queue whose submit() returns a std::future of the result. Include doc comments, then a few GoogleTest tests.
Write a C# 12 record: a semantic version (SemVer 2.0) that parses, compares and matches ranges such as ^1.2.0 and ~2.3. Include XML doc comments, then a few xUnit tests.
Write an ES2023 JavaScript module for Node 22: a small router that matches paths with :params and * wildcards and picks the most specific route. Include JSDoc comments, then a few node:test tests.
Write a Swift actor: a download queue that runs at most n downloads at once, with priorities and cancellation of a queued job. Include doc comments, then a few XCTest tests.
Write a Go package: a worker pool over a context that collects results on a channel and stops the remaining work at the first error. Include doc comments, then a few tests.
Write a Rust struct: a tracker of the last n f64 samples in a ring buffer that gives their moving average and percentiles. Include doc comments, then a few #[test] unit tests.
Write a TypeScript class: a typed finite-state machine with states, events, guards and entry and exit actions that rejects unknown transitions. Include TSDoc comments, then a few Vitest tests.
Write a Python 3.12 class: a thread-safe memoizing decorator with a size limit, a TTL per entry and hit and miss statistics. Include docstrings and type hints, then a few pytest tests.)sample";
}

} // namespace nibbler::BenchmarkSamples
