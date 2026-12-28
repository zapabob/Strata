From Stdlib Require Import Arith Lia ZArith.

Theorem pigeon (m : nat) (f : nat -> nat)
  (bounded : forall i, i <= m -> f i < m)
  (inj : forall i j, i <= m -> j <= m -> f i = f j -> i = j) : False.
Proof.
  revert f bounded inj. induction m as [|m ih]; intros f bounded inj.
  - specialize (bounded 0 (le_n 0)). lia.
  - pose (g := fun i => if Nat.eq_dec (f i) m then f (S m) else f i).
    pose proof (bounded (S m) (le_n _)) as last.
    assert (diff : forall i, i <= m -> f i <> f (S m)).
    { intros i hi eq. assert (i = S m) by (apply inj; lia). lia. }
    apply (ih g).
    + intros i hi. pose proof (bounded i (ltac:(lia))).
      pose proof (diff i hi). unfold g. destruct (Nat.eq_dec (f i) m); lia.
    + intros i j hi hj eq. pose proof (diff i hi). pose proof (diff j hj).
      apply inj; try lia. unfold g in eq.
      destruct (Nat.eq_dec (f i) m), (Nat.eq_dec (f j) m); lia.
Qed.

(* Same-length histories with i leading ones and m-i zeros. *)
Theorem no_exact (m : nat) (enc : nat -> nat) (readBit : nat -> nat -> bool)
  (bounded : forall i, i <= m -> enc i < m)
  (ok : forall i j, i <= m -> j < m -> (readBit (enc i) j = true <-> j < i)) : False.
Proof.
  apply (pigeon m enc bounded). intros i j hi hj eq.
  assert (same : forall k, k < m -> (k < i <-> k < j)).
  { intros k hk. rewrite <- (ok i k hi hk), <- (ok j k hj hk), eq. reflexivity. }
  destruct (Nat.lt_ge_cases i j).
  - specialize (same i (ltac:(lia))). lia.
  - destruct (Nat.lt_ge_cases j i); [specialize (same j (ltac:(lia))) | ]; lia.
Qed.

Definition summary (a b c d : nat) := (a+b+c+d, b+2*c+3*d).
Definition num (a b c d : nat) := 9*a+b+c+d.
Theorem adversary (scale : Z) (positive : (0 < scale)%Z) (decode : nat * nat -> Z) :
  (decode (summary 1 0 0 1) <= (Z.of_nat (num 1 0 0 1) - 4)*scale)%Z \/
  (decode (summary 0 1 1 0) >= (Z.of_nat (num 0 1 1 0) + 4)*scale)%Z.
Proof. change ((decode (2%nat,3%nat) <= 6*scale)%Z \/ (decode (2%nat,3%nat) >= 6*scale)%Z). lia. Qed.

Fixpoint capacity (k : nat) : nat :=
  match k with O => 1 | S j => capacity j + capacity j end.
Theorem resize (budget : nat) : budget < capacity budget.
Proof. induction budget; simpl; lia. Qed.

Theorem tier (dev rate ticks : nat) :
  exists n, forall hot moved : nat, hot <= dev -> n <= hot + moved -> rate*ticks < moved.
Proof. exists (dev + rate*ticks + 1). intros. lia. Qed.

Print Assumptions pigeon.
Print Assumptions no_exact.
Print Assumptions adversary.
Print Assumptions resize.
Print Assumptions tier.

Fixpoint bitAt (x j : nat) : nat :=
  match j with O => x mod 2 | S k => bitAt (x / 2) k end.

Theorem separate n x y (hx : x < 2^n) (hy : y < 2^n)
  (same : forall j, j < n -> bitAt x j = bitAt y j) : x = y.
Proof.
  revert x y hx hy same. induction n as [|n ih]; intros x y hx hy same.
  - simpl in hx, hy. lia.
  - rewrite Nat.pow_succ_r in hx, hy by lia.
    pose proof (same 0 (ltac:(lia))) as low.
    change (x mod 2 = y mod 2) in low.
    pose proof (Nat.div_mod x 2 (ltac:(lia))) as dx.
    pose proof (Nat.div_mod y 2 (ltac:(lia))) as dy.
    assert (upper : x / 2 = y / 2).
    { apply ih; try lia. intros j hj. exact (same (S j) (ltac:(lia))). }
    lia.
Qed.

Theorem state_bound n m (enc : nat -> nat) (readBit : nat -> nat -> nat)
  (bound : forall i, i < 2^n -> enc i < m)
  (exactRead : forall i j, i < 2^n -> j < n -> readBit (enc i) j = bitAt i j) :
  2^n <= m.
Proof.
  destruct (Nat.le_gt_cases (2^n) m) as [ok|small]; [exact ok|].
  exfalso. apply (pigeon m enc).
  - intros i hi. apply bound. lia.
  - intros i j hi hj eq. apply (separate n i j); try lia.
    intros k hk. rewrite <- (exactRead i k (ltac:(lia)) hk),
                           <- (exactRead j k (ltac:(lia)) hk), eq. reflexivity.
Qed.

Print Assumptions state_bound.
