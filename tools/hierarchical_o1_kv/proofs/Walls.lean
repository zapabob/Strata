import Init
namespace Walls

-- m+1 distinct histories cannot be assigned distinct codes below m.
theorem pigeon (m : Nat) (f : Nat → Nat)
    (bounded : ∀ i, i ≤ m → f i < m)
    (inj : ∀ i j, i ≤ m → j ≤ m → f i = f j → i = j) : False := by
  induction m generalizing f with
  | zero => have := bounded 0 (Nat.le_refl 0); omega
  | succ m ih =>
    let g := fun i => if f i = m then f (m+1) else f i
    have last := bounded (m+1) (Nat.le_refl _)
    have diff (i : Nat) (hi : i ≤ m) : f i ≠ f (m+1) := by
      intro eq
      have := inj i (m+1) (by omega) (by omega) eq
      omega
    apply ih g
    · intro i hi
      have := bounded i (by omega)
      have := diff i hi
      unfold g
      split <;> omega
    · intro i j hi hj eq
      have di := diff i hi
      have dj := diff j hj
      apply inj i j (by omega) (by omega)
      unfold g at eq
      split at eq <;> split at eq <;> omega

-- At length m, history i has i leading ones. Query the first differing bit.
theorem no_exact (m : Nat) (enc : Nat → Nat) (readBit : Nat → Nat → Bool)
    (bounded : ∀ i, i ≤ m → enc i < m)
    (ok : ∀ i j, i ≤ m → j < m → (readBit (enc i) j = true ↔ j < i)) : False := by
  apply pigeon m enc bounded
  intro i j hi hj eq
  have same (k : Nat) (hk : k < m) : k < i ↔ k < j := by
    rw [← ok i k hi hk, ← ok j k hj hk, eq]
  by_cases h : i < j
  · have := same i (by omega); omega
  by_cases h' : j < i
  · have := same j (by omega); omega
  omega

-- Integers scaled by 12. Same sum and first moment, query weights (9,1,1,1).
def summary (a b c d : Nat) := (a+b+c+d, b+2*c+3*d)
def num (a b c d : Nat) := 9*a+b+c+d
theorem adversary (scale : Int) (_positive : 0 < scale) (decode : Nat × Nat → Int) :
    let x := decode (summary 1 0 0 1)
    let y := decode (summary 0 1 1 0)
    x ≤ ((num 1 0 0 1 : Int) - 4)*scale ∨ y ≥ ((num 0 1 1 0 : Int) + 4)*scale := by
  change decode (2,3) ≤ (6 : Int)*scale ∨ decode (2,3) ≥ (6 : Int)*scale
  omega

-- Append to a full contiguous array at the k-th doubling.
def capacity : Nat → Nat
  | 0 => 1
  | .succ k => capacity k + capacity k
theorem resize (budget : Nat) : budget < capacity budget := by
  induction budget with
  | zero => exact Nat.zero_lt_succ _
  | succ k ih => rw [capacity]; omega

-- One byte per record, distinct records, full scan, at most dev bytes resident.
theorem tier (dev rate ticks : Nat) :
    ∃ n, ∀ hot moved : Nat, hot ≤ dev → n ≤ hot + moved → rate*ticks < moved := by
  refine ⟨dev + rate*ticks + 1, ?_⟩
  intro hot moved h cover
  omega

#print axioms pigeon
#print axioms no_exact
#print axioms adversary
#print axioms resize
#print axioms tier
-- A length-n binary history is a number below 2^n, least significant bit first.
def bitAt (x : Nat) : Nat → Nat
  | 0 => x % 2
  | .succ j => bitAt (x / 2) j

theorem separate (n x y : Nat) (hx : x < 2^n) (hy : y < 2^n)
    (same : ∀ j, j < n → bitAt x j = bitAt y j) : x = y := by
  induction n generalizing x y with
  | zero => simp only [Nat.pow_zero] at hx hy; omega
  | succ k ih =>
    rw [Nat.pow_succ] at hx hy
    have low := same 0 (Nat.zero_lt_succ _)
    change x % 2 = y % 2 at low
    have upper := ih (x/2) (y/2) (by omega) (by omega)
      (fun j hj => same (j+1) (Nat.succ_lt_succ hj))
    omega

theorem state_bound (n m : Nat) (enc : Nat → Nat) (readBit : Nat → Nat → Nat)
    (bound : ∀ i, i < 2^n → enc i < m)
    (exactRead : ∀ i j, i < 2^n → j < n → readBit (enc i) j = bitAt i j) :
    2^n ≤ m := by
  apply Nat.le_of_not_gt
  intro small
  apply pigeon m enc (fun i hi => bound i (Nat.lt_of_le_of_lt hi small))
  intro i j hi hj eq
  have xi := Nat.lt_of_le_of_lt hi small
  have xj := Nat.lt_of_le_of_lt hj small
  apply separate n i j xi xj
  intro k hk
  rw [← exactRead i k xi hk, ← exactRead j k xj hk, eq]

#print axioms state_bound
end Walls
