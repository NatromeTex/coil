module f;

import coil.test.AfterEach;
import coil.test.Assertions;
import coil.test.Mockito;
import coil.test.Test;
import coil.util.List;

class FailTest {
    private Int calls = 0;

    private void check(Int n) {
        calls = calls + 1;
        Assertions.assertEquals(n, calls, "calls");
    }

    @Test
    void helper() {
        check(1);
        check(1);
    }

    @Test
    void thrown() {
        String s = null;
        if (calls == 0)
            s.length();
    }

    @Test
    void custom() { throw new IllegalStateException("broken", new RuntimeException("cause")); }

    @Test
    void sameText() { Assertions.assertEquals("1", 1); }

    @Test
    void numbers() {
        Assertions.assertEquals(1, 1.0);
        Assertions.assertEquals(0.3, 0.1 + 0.2, 0.0001);
        Assertions.assertNotEquals(1, 2);
        Assertions.assertArrayEquals(new Int[] {1, 2}, new Int[] {1, 2});
        Assertions.assertInstanceOf(String.class, "x");
        Assertions.assertDoesNotThrow(() -> check(1));
        Assertions.assertArrayEquals(new Int[] {1, 2}, new Int[] {1, 3});
    }

    @Test
    void wrongException() {
        Assertions.assertThrows(IllegalStateException.class, () -> { throw new IllegalArgumentException("other"); });
    }

    @Test
    void noException() { Assertions.assertThrows(IllegalStateException.class, () -> {}, "should fail"); }

    @Test
    void all() {
        Assertions.assertAll(() -> Assertions.assertTrue(false), () -> check(1), () -> Assertions.fail("no"));
    }

    @Test
    void notInvoked() {
        Paint paint = Mockito.mock(Paint.class);
        paint.use(new Point(1), List.of(new Point(2)), Color.RED);
        Mockito.verify(paint).use(new Point(1), List.of(new Point(2)), Color.RED);
        Mockito.verify(paint).use(new Point(1), List.of(new Point(2)), Color.GREEN);
    }

    @Test
    void nested() {
        Paint paint = Mockito.mock(Paint.class);
        Point p = new Point(1);
        p.next = List.of(2);
        paint.use(p, null, null);
        Point q = new Point(1);
        q.next = List.of(3);
        Mockito.verify(paint, Mockito.never()).use(q, null, null);
        Mockito.verify(paint, Mockito.times(2)).use(p, null, null);
    }

    @Test
    void neverWanted() {
        Paint paint = Mockito.mock(Paint.class);
        paint.where();
        Mockito.verify(paint, Mockito.never()).where();
    }

    @Test
    void moreInteractions() {
        Paint paint = Mockito.mock(Paint.class);
        paint.where();
        Mockito.verifyNoMoreInteractions(paint);
    }

    @Test
    void halfMatchers() {
        Paint paint = Mockito.mock(Paint.class);
        Mockito.when(paint.use(Mockito.any(), List.of(), Color.RED)).thenReturn(2);
    }

    @Test
    void notAMock() { Mockito.verify(new Paint()).where(); }

    @Test
    void notACall() { Mockito.when("x").thenReturn("y"); }

    @Test
    void wrongType() {
        Paint paint = Mockito.mock(Paint.class);
        Mockito.doReturn("x").when(paint).where();
        paint.where();
    }

    @AfterEach
    void after() throws Exception { if (calls == 2) throw new Exception("after"); }
}
