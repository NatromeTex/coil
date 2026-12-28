module m;

import coil.test.ArgumentMatchers;
import coil.test.Assertions;
import coil.test.Mockito;
import coil.test.Test;
import coil.util.List;
import coil.util.Map;
import coil.util.Optional;

class MachineTest {
    private Machine machine = Mockito.mock(Machine.class);

    @Test
    void defaults() {
        Assertions.assertEquals(0, machine.run());
        Assertions.assertEquals(0, machine.run(3));
        Assertions.assertNull(machine.run("x"));
        Assertions.assertNull(machine.tree(new Tree()));
        Assertions.assertFalse(machine.ready());
        Assertions.assertTrue(machine.map().isEmpty());
        Assertions.assertEquals(0, machine.getSize());
        Assertions.assertNull(machine.getRoot());
        Assertions.assertNull(machine.name());
        Assertions.assertNull(machine.title());
        Assertions.assertEquals(42, Machine.fixed());
        Assertions.assertEquals("same", machine.same("same"));
        Assertions.assertNull(machine.first(new Pair(1, "a")));
        machine.later("x");
        machine.reset();
        Mockito.verify(machine).reset();
        Mockito.verify(machine).later("x");
    }

    @Test
    void overloads() {
        Mockito.when(machine.run(3)).thenReturn(30);
        Mockito.when(machine.run(ArgumentMatchers.anyString())).thenReturn("any");
        Mockito.when(machine.run(ArgumentMatchers.contains("z"))).thenReturn("z");
        Assertions.assertEquals(30, machine.run(3));
        Assertions.assertEquals(0, machine.run());
        Assertions.assertEquals("any", machine.run("a"));
        Assertions.assertEquals("z", machine.run("aza"));
        Mockito.verify(machine, Mockito.never()).run(4);
    }

    @Test
    void inherited() {
        Mockito.when(machine.remember(new Pair(1, "a"))).thenReturn(new Pair(2, "b"));
        Assertions.assertEquals(new Pair(2, "b"), machine.remember(new Pair(1, "a")));
        Assertions.assertNull(machine.remember(new Pair(1, "x")));
        Base<Pair> base = machine;
        Assertions.assertEquals(new Pair(2, "b"), base.remember(new Pair(1, "a")));
    }

    @Test
    void equalByFields() {
        Tree one = tree("a", "b");
        Mockito.when(machine.tree(one)).thenReturn(one);
        Assertions.assertEquals("a", machine.tree(tree("a", "b")).getLabel());
        Assertions.assertNull(machine.tree(tree("a", "c")));
        Assertions.assertNull(machine.tree(new BigTree(true)));
        Mockito.when(machine.tree(new BigTree(true))).thenReturn(new Tree());
        Assertions.assertNotNull(machine.tree(new BigTree(true)));
        Assertions.assertNull(machine.tree(new BigTree(false)));
        Mockito.when(machine.leaf(new Tree.Leaf(1.0))).thenReturn(new Tree.Leaf(2.0));
        Assertions.assertEquals(2.0, machine.leaf(new Tree.Leaf(1.0)).size);
    }

    private Tree tree(String label, String child) {
        Tree t = new Tree();
        Tree c = new Tree();
        c.setLabel(child);
        t.setLabel(label);
        t.setChildren(List.of(c));
        t.setPairs(Map.of("p", new Pair(1, child)));
        return t;
    }

    @Test
    void varargs() {
        Mockito.when(machine.sum(1, 2)).thenReturn(3);
        Assertions.assertEquals(3, machine.sum(1, 2));
        Assertions.assertEquals(0, machine.sum(1));
        Mockito.verify(machine).sum(1);
    }

    @Test
    void guarded() {
        Mockito.when(machine.guarded()).thenReturn(7);
        Mockito.when(machine.callsGuarded()).thenAnswer(i -> machine.guarded() + 1);
        Assertions.assertEquals(8, machine.callsGuarded());
    }

    @Test
    void notMocked() {
        Machine real = new Machine(4);
        Assertions.assertEquals(4, real.getSize());
        Assertions.assertEquals("The base", real.title());
        Assertions.assertEquals(new Pair(1, "a"), real.first(new Pair(1, "a")));
        Assertions.assertEquals(2, new FastMachine().run());
        Assertions.assertEquals("The base", new FastMachine().title());
        Assertions.assertEquals(5, real.callsGuarded());
    }

    @Test
    void subclass() {
        FastMachine fast = Mockito.mock(FastMachine.class);
        Mockito.when(fast.run()).thenReturn(5);
        Mockito.when(fast.title()).thenReturn("fast");
        Machine same = fast;
        Named named = fast;
        Assertions.assertEquals(5, same.run());
        Assertions.assertEquals("fast", named.title());
        Assertions.assertEquals(0, same.sum(1, 2));
        Mockito.verify(fast).run();
    }

    @Test
    void interfaces() {
        PairFinder finder = Mockito.mock(PairFinder.class);
        Mockito.when(finder.find(Mockito.eq("k"))).thenReturn(Optional.of(new Pair(1, "k")));
        Mockito.when(finder.all(1, 2)).thenReturn(List.of(new Pair(3, "x")));
        Assertions.assertEquals("k", finder.find("k").get().b());
        Assertions.assertTrue(finder.find("other").isEmpty());
        Assertions.assertEquals(1, finder.all(1, 2).size());
        Assertions.assertTrue(finder.all().isEmpty());
        Assertions.assertNull(finder.title());
        Finder<Pair> same = finder;
        Assertions.assertEquals(1, same.all(1, 2).size());
        Mockito.verify(finder, Mockito.times(2)).all(1, 2);
    }

    @Test
    void assertions() {
        Assertions.assertEquals(List.of(1, 2), List.of(1, 2));
        Assertions.assertEquals(Map.of("a", 1), Map.of("a", 1));
        Assertions.assertEquals(Level.HIGH, Level.HIGH, "levels");
        Assertions.assertEquals('x', 'x');
        Assertions.assertEquals(null, null);
        Assertions.assertAll();
    }
}
