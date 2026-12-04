# Week 10 Day 4 - Transaction Persistence

## GitHub repository

https://github.com/AleHdzB/TA_CAPSTONE

## Clone the repository and go to the branch

```bash
git clone https://github.com/AleHdzB/TA_CAPSTONE.git
cd TA_CAPSTONE
git checkout w10d4database
```

## Compile and run the project

From the project root:

```bash
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build -j2
```

Initialize an empty SQLite database (test/provisioning database):

```bash
python3 tools/init_database.py --db /tmp/day04-transactions.sqlite --reset
```

Run the gateway (it keeps the same 2 command-line arguments and reads the DB path from `ISO8583_DB_PATH`):

```bash
ISO8583_DB_PATH=/tmp/day04-transactions.sqlite ./build/gateway 127.0.0.1:8500 127.0.0.1:8501
```

- `127.0.0.1:8500` is the local listen address.
- `127.0.0.1:8501` is the upstream authorizer address.

## Run the tests

Parser regression (Day 3):

```bash
ctest --test-dir build --output-on-failure
```

Original gateway integration regression (Day 3):

```bash
python3 tests/test_gateway_integration.py --gateway ./build/gateway
```

Day 4 persistence acceptance tests:

```bash
python3 tests/public/test_persistence.py --gateway ./build/gateway
```

## Theoretical questions (SQL / databases)

### 1. What is SQL injection? Explain the difference between the SQL statement and its bound parameter values, and why parameterized queries protect against this vulnerability.

SQL injection is when someone puts malicious SQL code inside an input value and the program ends up executing it as part of a query. This happens when we build SQL by concatenating user-controlled data directly into the query string.

The SQL statement is the query structure itself, for example `SELECT id FROM transactions WHERE stan = :stan AND rrn = :rrn`. The bound parameter values are just data that fill those placeholders, like the actual STAN or RRN. When I use parameterized queries, the database treats the statement and the values separately: the SQL is parsed/compiled as a command, and the values are passed as data, not as executable SQL. So even if a value contains something like `' OR 1=1 --`, it is stored/compared as text and cannot change the meaning of the query. That is why parameterized queries protect against SQL injection.

### 2. Explain the purpose of a primary key and a foreign key in a relational database. Give an example of how each could be used in a transaction-processing system.

A primary key is a column (or set of columns) that uniquely identifies each row in a table. It cannot be duplicated and it should not be NULL. A foreign key is a column in one table that references the primary key of another table, and it is used to keep relationships between tables consistent.

For example, in a transaction-processing system, the `transactions` table could have `id INTEGER PRIMARY KEY` so each transaction record has its own unique identifier. If we also had a `terminals` table with `terminal_id` as primary key, then `transactions.terminal_id` could be a foreign key pointing to `terminals.terminal_id`. That way, a transaction can only reference a terminal that actually exists.

### 3. A transaction requires two related database updates, but the second one fails. Explain atomicity and how COMMIT and ROLLBACK preserve a consistent result.

Atomicity means that a group of database operations is treated as one single unit: either all of them succeed, or none of them are applied. You don’t want half of the changes saved.

In this case, I would start a transaction, do the first update, then do the second update. If the second update fails, I call `ROLLBACK` so the database undoes the first update and goes back to the previous consistent state. If both updates succeed, I call `COMMIT` and then both changes become permanent together. This prevents inconsistent data, like one table showing an update that depends on another update that never happened.

### 4. Two database clients read the same record and both attempt to update it. What is a lost update? Explain one database-level method of preventing it.

A lost update happens when two clients read the same record at the same time, both calculate a new value based on the old one, and then the last write overwrites the first one. The first update is lost because it was replaced without considering it.

One database-level way to prevent this is to use proper locking/transaction isolation. For example, you can start a transaction and lock the row when reading it (like `SELECT ... FOR UPDATE` in databases that support it), or use `BEGIN IMMEDIATE`/write transactions so writes are serialized. Another option is optimistic concurrency control, where you update only if the row still has the version/value you originally read (and check affected rows). If it changed, the update fails and the client retries.

### 5. A database contains millions of transaction records. Explain how an index can speed up searches by a transaction reference and date, and identify one cost of maintaining indexes.

An index is like an organized lookup structure that helps the database find rows without scanning the whole table. If I create an index on columns like transaction reference and date (for example `stan`, `rrn`, and `transaction_date`), SQLite can jump directly to the matching entries instead of checking millions of rows one by one. That makes searches and correlation lookups much faster.

The cost is that indexes take extra disk space and they also make writes slower. Every time I insert, update, or delete a row, the database has to update the index too, not just the table. So indexes speed up reads but add maintenance overhead on writes.
