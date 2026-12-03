package main

import "testing"

func queueSession() (*GameSession, *Player) {
	p := &Player{PlayerID: 1}
	return &GameSession{Players: map[uint32]*Player{1: p}}, p
}

func TestInputQueueConsumesOnePerTick(t *testing.T) {
	s, p := queueSession()
	s.SetInput(p, 1, 1, 0, 1, 0)
	s.SetInput(p, 2, 2, 0, 0, 1)
	s.SetInput(p, 3, 3, 0, -1, 0)

	want := []struct {
		seq  uint32
		x, z float32
	}{{1, 1, 0}, {2, 0, 1}, {3, -1, 0}, {3, -1, 0}} // the last input repeats once the queue is empty
	for tick, w := range want {
		p.consumeInput()
		if p.LastInputSeq != w.seq || p.MoveX != w.x || p.MoveZ != w.z {
			t.Fatalf("tick %d: got seq %d move (%v, %v), want seq %d move (%v, %v)",
				tick, p.LastInputSeq, p.MoveX, p.MoveZ, w.seq, w.x, w.z)
		}
	}
}

func TestInputQueueDropsDuplicatesAndOldSequences(t *testing.T) {
	s, p := queueSession()
	s.SetInput(p, 5, 5, 0, 1, 0)
	s.SetInput(p, 5, 5, 0, 0, 1) // duplicate
	s.SetInput(p, 4, 4, 0, 0, 1) // arrived late
	if len(p.Inputs) != 1 {
		t.Fatalf("queue has %d inputs, want 1", len(p.Inputs))
	}
	p.consumeInput()
	s.SetInput(p, 5, 5, 0, 0, 1) // already applied
	if len(p.Inputs) != 0 {
		t.Fatalf("an applied sequence was queued again")
	}
}

func TestInputQueueIsBounded(t *testing.T) {
	s, p := queueSession()
	for seq := uint32(1); seq <= MaxQueuedInputs+5; seq++ {
		s.SetInput(p, seq, seq, 0, 0, 0)
	}
	if len(p.Inputs) != MaxQueuedInputs {
		t.Fatalf("queue has %d inputs, want %d", len(p.Inputs), MaxQueuedInputs)
	}
	p.consumeInput()
	if p.LastInputSeq != 6 {
		t.Fatalf("oldest kept input is %d, want 6", p.LastInputSeq)
	}
}

func TestInputQueueClampsAndSanitizes(t *testing.T) {
	s, p := queueSession()
	s.SetInput(p, 1, 1, 0, 3, 4)
	p.consumeInput()
	if l := p.MoveX*p.MoveX + p.MoveZ*p.MoveZ; l < 0.999 || l > 1.001 {
		t.Fatalf("move length² %v, want 1", l)
	}
}

func TestInputQueueTrimsLastingBacklog(t *testing.T) {
	s, p := queueSession()
	seq := uint32(0)
	send := func() { seq++; s.SetInput(p, seq, seq, 0, 0, 0) }
	for i := 0; i < 6; i++ { // a burst: the queue is 6 deep
		send()
	}
	// Steady state afterwards: one input in, one input out per tick.
	for tick := 0; tick < 4*BacklogTicksLimit; tick++ {
		send()
		p.consumeInput()
	}
	if len(p.Inputs) > TargetQueuedInputs {
		t.Fatalf("backlog of %d inputs never drained", len(p.Inputs))
	}
	if p.LastInputSeq != seq-uint32(len(p.Inputs)) {
		t.Fatalf("ack %d does not match the newest consumed input", p.LastInputSeq)
	}
}

func TestInputQueueKeepsSmallJitterBuffer(t *testing.T) {
	s, p := queueSession()
	seq := uint32(0)
	send := func() { seq++; s.SetInput(p, seq, seq, 0, 0, 0) }
	send()
	send()
	for tick := 0; tick < 4*BacklogTicksLimit; tick++ {
		send()
		p.consumeInput()
		if p.LastInputSeq != uint32(tick+1) {
			t.Fatalf("tick %d: an input was skipped although the queue stayed within the jitter allowance", tick)
		}
	}
}
