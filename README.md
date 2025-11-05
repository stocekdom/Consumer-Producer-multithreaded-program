# Multithreaded Problem Solving Optimizer

## Overview

This program implements a multithreaded consumer–producer simulation designed to solve polygon triangulation problems efficiently.
Each company (producer) continuously provides packs of polygon optimization problems to be solved.
The system (consumer) uses a pool of worker threads to process these problems concurrently, ensuring correct synchronization, task distribution, and ordered delivery of results.
The problems are solved with solver classes that get loaded with problems. Current implementation assumes that each solver can only be used on time and has a limited capacity and there's also a limited capacity of solvers

The program demonstrates an advanced threading architecture that separates:

**Receiving threads** – retrieve new problem packs from companies,

**Worker threads** – perform computationally intensive tasks (triangulation, counting possible triangulations) and handling solver loading and replacing

**Sending threads** – return completed problem packs in the same order they were received to the companies.

The example problem involves minimizing material usage in the triangulation of non-convex polygons (finding the minimal total edge length) and counting all possible triangulations for a given shape.
Each company may supply multiple problem batches, and all results must be returned in the correct order, even when processed in parallel.

## Extensibility

Although this implementation solves a polygon triangulation problem,
the framework is generic and problem-agnostic and can be easily modified to solve any kind of problems.

By replacing the internal solvers (CProgtestSolver) with your own computation modules,
the same structure can be used to parallelize any type of problem where:

1. Tasks arrive asynchronously from multiple sources,

2. Tasks can be processed independently,

3. Results must be returned in the same order they were received.

4. (optionally) Solvers have limited capacity
