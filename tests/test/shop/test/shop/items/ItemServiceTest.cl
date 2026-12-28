module shop.items;

import coil.test.ArgumentCaptor;
import coil.test.Assertions;
import coil.test.BeforeEach;
import coil.test.DisplayName;
import coil.test.Mockito;
import coil.test.Test;
import coil.util.Optional;

@DisplayName("ItemService, with mocks")
class ItemServiceTest {
    private ItemRepository items;
    private Mailer mailer;
    private Rates rates;
    private ItemService service;

    @BeforeEach
    void setUp() {
        items = Mockito.mock(ItemRepository.class);
        mailer = Mockito.mock(Mailer.class);
        rates = Mockito.mock(Rates.class);
        service = new ItemService(items, mailer, rates);
    }

    @Test
    @DisplayName("a new item is saved, and announced")
    void add() {
        Item saved = new Item("pen", 2.5);
        saved.setId(7);
        Mockito.when(items.save(Mockito.any())).thenReturn(saved);

        Assertions.assertEquals(7, service.add("pen", 2.5).getId());
        Mockito.verify(items).save(new Item("pen", 2.5));
        Mockito.verify(mailer, Mockito.times(1)).send(Mockito.eq("shop@x.org"), Mockito.endsWith("pen"));
        Mockito.verifyNoMoreInteractions(items);
        Mockito.verifyNoInteractions(rates);
    }

    @Test
    void negativePrice() {
        IllegalArgumentException e = Assertions.assertThrows(IllegalArgumentException.class, () -> service.add("pen", -1.0));
        Assertions.assertEquals("price must not be negative", e.getMessage());
        Mockito.verify(items, Mockito.never()).save(Mockito.any());
    }

    @Test
    void defaults() {
        Assertions.assertNull(service.find(1));
        Assertions.assertTrue(service.all().isEmpty());
        Assertions.assertEquals(0, items.count());
        Assertions.assertFalse(mailer.send("a", "b"));
        Assertions.assertNull(mailer.getSent() == 0 ? null : "sent");
        Assertions.assertTrue(items.findByName("x").isEmpty());
    }

    @Test
    void consecutiveAnswers() {
        Mockito.when(mailer.getSent()).thenReturn(1, 2).thenThrow(new IllegalStateException("full"));
        Assertions.assertEquals(1, mailer.getSent());
        Assertions.assertEquals(2, mailer.getSent());
        Assertions.assertThrows(IllegalStateException.class, () -> mailer.getSent());
        Assertions.assertThrows(IllegalStateException.class, () -> mailer.getSent());
        Mockito.reset(mailer);
        Assertions.assertEquals(0, mailer.getSent());
    }

    @Test
    void answers() {
        Mockito.when(items.save(Mockito.any(Item.class))).thenAnswer(i -> i.getArgument(0));
        Mockito.when(items.findById(Mockito.anyInt())).thenAnswer(i -> {
            Item found = new Item("n" + i.getArgument(0, Int.class), 1.0);
            return Optional.of(found);
        });
        Assertions.assertEquals("cup", service.add("cup", 1.0).getName());
        Assertions.assertEquals("n5", service.find(5).getName());
    }

    @Test
    void voidMethods() {
        Mockito.doThrow(new IllegalStateException("offline")).when(rates).refresh();
        Assertions.assertThrows(IllegalStateException.class, () -> rates.refresh());
        Mockito.doNothing().when(rates).refresh();
        rates.refresh();
        Mockito.doReturn(3.0).when(rates).convert(2.0, "USD");
        Assertions.assertEquals(3, rates.convert(2.0, "USD"));
        Assertions.assertEquals(0.0, rates.convert(2.0, "EUR"));
        Mockito.verify(rates, Mockito.atLeast(2)).refresh();
        Mockito.verify(rates, Mockito.atMost(2)).refresh();
        Mockito.verify(rates, Mockito.atLeastOnce()).convert(Mockito.anyDouble(), Mockito.startsWith("U"));
    }

    @Test
    void captor() {
        ArgumentCaptor<Item> saved = ArgumentCaptor.forClass(Item.class);
        service.add("a", 1.0);
        service.add("b", 2.0);
        Mockito.verify(items, Mockito.times(2)).save(saved.capture());
        Assertions.assertEquals("b", saved.getValue().getName());
        Assertions.assertEquals(2, saved.getAllValues().size());
        Mockito.verify(items).save(Mockito.argThat(Item.class, item -> item.getName().equals("a")));
    }

    @Test
    void abstractClass() {
        Rounding rounding = Mockito.mock(Rounding.class);
        Mockito.when(rounding.round(1.234)).thenReturn(1.23);
        Mockito.when(rounding.describe()).thenReturn("mocked");
        Assertions.assertEquals(1.23, rounding.round(1.234));
        Assertions.assertEquals(0.0, rounding.round(9.9));
        Assertions.assertEquals("mocked", rounding.describe());
    }
}
