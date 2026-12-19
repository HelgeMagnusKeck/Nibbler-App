// The source files the benchmark's coding tests give the model to rewrite, edit and
// test: a C++ header, a C# file and a JavaScript module of about a hundred lines each.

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

} // namespace nibbler::BenchmarkSamples
