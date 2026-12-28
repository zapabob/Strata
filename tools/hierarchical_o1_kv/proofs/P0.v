From Stdlib Require Import List Arith ZArith Ring.
Import ListNotations.

Inductive stage := empty | one | two | three.
Definition pending s :=
  match s with empty => 0 | one => 1 | two => 2 | three => 3 end.
Definition mass s t p := pending s + p + 4*t.
Definition after (b : bool) s t p :=
  if b then mass s t (S p) else
    match s with
    | empty => mass one t p
    | one => mass two t p
    | two => mass three t p
    | three => mass empty (S t) p
    end.

Theorem conserve b s t p : after b s t p = S (mass s t p).
Proof. destruct b, s; unfold after, mass; simpl; repeat rewrite Nat.add_succ_r; reflexivity. Qed.

Fixpoint hits (x : nat) (xs : list nat) : nat :=
  match xs with
  | [] => 0
  | y :: ys => if Nat.eqb x y then S (hits x ys) else hits x ys
  end.
Fixpoint route (xs : list (nat * bool)) : list nat * list nat :=
  match xs with
  | [] => ([], [])
  | (x,b) :: ys => let r := route ys in
    if b then (x :: fst r, snd r) else (fst r, x :: snd r)
  end.

Theorem exclusive x xs :
  hits x (fst (route xs)) + hits x (snd (route xs)) = hits x (map fst xs).
Proof.
  induction xs as [|[y b] ys IH]; [reflexivity|].
  destruct b; simpl; destruct (Nat.eqb x y); rewrite <- IH; try rewrite Nat.add_succ_r; reflexivity.
Qed.

Inductive Ledger : nat -> nat -> nat -> Prop :=
| start : Ledger 0 0 0
| keep n live gone : Ledger n live gone -> Ledger (S n) (S live) gone
| drop n live gone : Ledger n (S live) gone -> Ledger n live (S gone).

Theorem account n live gone (run : Ledger n live gone) : live + gone = n.
Proof.
  induction run as [|n l g step IH|n l g step IH].
  - reflexivity.
  - simpl. rewrite IH. reflexivity.
  - rewrite Nat.add_succ_r. exact IH.
Qed.

Open Scope Z_scope.
Theorem affine_sum (p q r t h k a b c d : Z) :
  p*(h+a*k) + q*(h+b*k) + r*(h+c*k) + t*(h+d*k) =
  (p+q+r+t)*h + (p*a+q*b+r*c+t*d)*k.
Proof. ring. Qed.
Print Assumptions account.
Print Assumptions affine_sum.
Theorem rotate_dot (c s d x y u v : Z) (unit : c*c + s*s = d*d) :
  (c*x-s*y)*(c*u-s*v) + (s*x+c*y)*(s*u+c*v) = d*d*(x*u+y*v).
Proof. rewrite <- unit. ring. Qed.

Theorem restore_phase (epoch pos : Z) : epoch + (pos - epoch) = pos.
Proof. ring. Qed.
Print Assumptions conserve.
Print Assumptions exclusive.
Print Assumptions rotate_dot.
Print Assumptions restore_phase.

Definition sq (x : Z) := x*x.
Definition err4 (m b a : Z) :=
  2 * (sq (m-b-9*a) + sq (b+3*a) + sq (b-3*a) + sq (b-9*a) +
       sq (b+3*a) + sq (m-b-a) + sq (b-a) + sq (b-3*a)).
Theorem ls_witness : err4 20 5 1 = 800.
Proof. reflexivity. Qed.
Theorem dyadic_witness : err4 64 16 3 = 8208.
Proof. reflexivity. Qed.
Print Assumptions ls_witness.
Print Assumptions dyadic_witness.

Theorem preserve_sum (h a b : Z) :
  (h-a) + (h-b) + (h+b) + (h+a) = h+h+h+h.
Proof. ring. Qed.
Print Assumptions preserve_sum.

Module Peano.
Fixpoint plus (n m : nat) : nat :=
  match m with O => n | S k => S (plus n k) end.
Fixpoint four (n : nat) : nat :=
  match n with O => O | S t => S (S (S (S (four t)))) end.
Lemma slide n m : plus (S n) m = S (plus n m).
Proof. induction m as [|m ih]. reflexivity. exact (f_equal S ih). Qed.

Inductive Run : nat -> stage -> nat -> nat -> Prop :=
| start : Run O empty O O
| pin n s t p : Run n s t p -> Run (S n) s t (S p)
| first n t p : Run n empty t p -> Run (S n) one t p
| second n t p : Run n one t p -> Run (S n) two t p
| third n t p : Run n two t p -> Run (S n) three t p
| flush n t p : Run n three t p -> Run (S n) empty (S t) p.

Theorem prefix_mass n s t p (r : Run n s t p) :
  plus (plus (four t) (pending s)) p = n.
Proof.
  induction r; simpl in *.
  - reflexivity.
  - exact (f_equal S IHr).
  - rewrite slide, IHr. reflexivity.
  - rewrite slide, IHr. reflexivity.
  - rewrite slide, IHr. reflexivity.
  - rewrite slide, IHr. reflexivity.
Qed.
Print Assumptions prefix_mass.
End Peano.
