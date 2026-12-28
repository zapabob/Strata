import Init
namespace Hakua

-- The three possible partial tiles plus the empty stage.
inductive Stage where
  | empty | one | two | three
open Stage

def pending : Stage → Nat
  | empty => 0
  | one => 1
  | two => 2
  | three => 3

-- tiles and pins count logical admissions before explicit retention losses.
def mass (s : Stage) (tiles pins : Nat) := tiles * 4 + pins + pending s

def after (pin : Bool) (s : Stage) (t p : Nat) : Nat :=
  if pin then mass s t (p+1) else
    match s with
    | empty => mass one t p
    | one => mass two t p
    | two => mass three t p
    | three => mass empty (t+1) p

theorem conserve (b : Bool) (s : Stage) (t p : Nat) :
    after b s t p = Nat.succ (mass s t p) := by
  cases b <;> cases s <;> simp only [after, mass, pending, Bool.false_eq_true,
    ite_false, ite_true, Nat.add_zero, Nat.succ_mul]
  all_goals first | rfl | rw [Nat.add_right_comm]

-- Count visits to an arbitrary position, even for streams with repeated labels.
def hits (x : Nat) : List Nat → Nat
  | [] => 0
  | y :: ys => if x == y then Nat.succ (hits x ys) else hits x ys

def route : List (Nat × Bool) → List Nat × List Nat
  | [] => ([], [])
  | (x, b) :: xs =>
    let r := route xs
    if b then (x :: r.1, r.2) else (r.1, x :: r.2)

theorem exclusive (x : Nat) (xs : List (Nat × Bool)) :
    hits x (route xs).1 + hits x (route xs).2 = hits x (xs.map Prod.fst) := by
  induction xs with
  | nil => rfl
  | cons head tail ih =>
    obtain ⟨y,b⟩ := head
    cases b <;> cases h : (x == y) <;> simp [route, hits, h, Nat.succ_add, ← Nat.add_assoc, ih]

-- Signed integer numerators with common denominator d, valid for any Pythagorean triple.
theorem rotate_dot (c s d x y u v : Int) (unit : c*c + s*s = d*d) :
    (c*x-s*y)*(c*u-s*v) + (s*x+c*y)*(s*u+c*v) = d*d*(x*u+y*v) := by
  rw [← unit]
  simp only [Int.sub_eq_add_neg, Int.add_mul, Int.mul_add, Int.neg_mul, Int.mul_neg, Int.neg_add, Int.neg_neg]
  have cancel (a b r : Int) : -a + a + (-b + b) + r = r := by rw [Int.add_left_neg, Int.add_left_neg, Int.zero_add, Int.zero_add]
  apply Eq.trans _ (cancel (c*x*(s*v)) (s*y*(c*u)) _)
  simp only [Int.mul_comm, Int.mul_left_comm, Int.add_assoc, Int.add_comm, Int.add_left_comm]

theorem restore_phase (epoch pos : Int) : epoch + (pos - epoch) = pos := by
  rw [Int.add_comm, Int.sub_add_cancel]

-- Integer numerator of an affine tile. The weights may share any denominator.
-- Choosing a,b,c,d = -3,-1,1,3 and h = twice the intercept clears half steps.
theorem affine_sum (p q r t h k a b c d : Int) :
    p*(h+a*k) + q*(h+b*k) + r*(h+c*k) + t*(h+d*k) =
    (p+q+r+t)*h + (p*a+q*b+r*c+t*d)*k := by
  simp only [Int.mul_add, Int.add_mul, Int.mul_assoc, Int.add_assoc, Int.add_comm, Int.add_left_comm]

-- Prefix accounting, including explicit eviction. S is the Peano successor.
inductive Ledger : Nat → Nat → Nat → Prop where
  | start : Ledger 0 0 0
  | keep {n live gone} : Ledger n live gone → Ledger n.succ live.succ gone
  | drop {n live gone} : Ledger n live.succ gone → Ledger n live gone.succ

theorem account {n live gone : Nat} (run : Ledger n live gone) : live + gone = n := by
  induction run with
  | start => rfl
  | keep _ ih => rw [Nat.succ_add, ih]
  | drop _ ih => rw [Nat.succ_add] at ih; exact ih

-- w = 2u.  For A = b 11ᵀ + a wwᵀ the entrywise squared error to mI
-- has two row types, each appearing twice.  These are finite witnesses only.
def sq (x : Int) := x*x
def err4 (m b a : Int) :=
  2 * (sq (m-b-9*a) + sq (b+3*a) + sq (b-3*a) + sq (b-9*a) +
       sq (b+3*a) + sq (m-b-a) + sq (b-a) + sq (b-3*a))

theorem ls_witness : err4 20 5 1 = 800 := by rfl
theorem dyadic_witness : err4 64 16 3 = 8208 := by rfl

-- Sum of two symmetric pairs. h is the scaled mean and a,b are offsets.
theorem preserve_sum (h a b : Int) :
    (h-a) + (h-b) + (h+b) + (h+a) = h+h+h+h := by
  have cancel : -a+a + (-b+b) + (h+h+h+h) = h+h+h+h := by
    rw [Int.add_left_neg, Int.add_left_neg, Int.zero_add, Int.zero_add]
  apply Eq.trans _ cancel
  simp only [Int.sub_eq_add_neg, Int.add_assoc, Int.add_comm, Int.add_left_comm]

#print axioms preserve_sum
#print axioms ls_witness
#print axioms dyadic_witness
#print axioms account
#print axioms affine_sum
#print axioms conserve
#print axioms exclusive
#print axioms rotate_dot
#print axioms restore_phase
-- Prefix theorem using only zero, successor, recursion and induction.
namespace Peano
def plus (n : Nat) : Nat → Nat
  | 0 => n
  | .succ m => (plus n m).succ

def four : Nat → Nat
  | 0 => 0
  | .succ t => (four t).succ.succ.succ.succ

theorem slide (n m : Nat) : plus n.succ m = (plus n m).succ := by
  induction m with
  | zero => rfl
  | succ m ih => exact congrArg Nat.succ ih

inductive Run : Nat → Stage → Nat → Nat → Prop where
  | start : Run 0 empty 0 0
  | pin {n s t p} : Run n s t p → Run n.succ s t p.succ
  | first {n t p} : Run n empty t p → Run n.succ one t p
  | second {n t p} : Run n one t p → Run n.succ two t p
  | third {n t p} : Run n two t p → Run n.succ three t p
  | flush {n t p} : Run n three t p → Run n.succ empty t.succ p

theorem prefix_mass {n s t p} (r : Run n s t p) :
    plus (plus (four t) (pending s)) p = n := by
  induction r with
  | start => rfl
  | pin _ ih => exact congrArg Nat.succ ih
  | first _ ih | second _ ih | third _ ih | flush _ ih =>
    exact Eq.trans (slide _ _) (congrArg Nat.succ ih)
#print axioms prefix_mass
end Peano
end Hakua
