//============================================================= (с) A.Kolesov ==
// Keyboard.hpp
// Библиотека для работы с клавиатурой.
// - проверяет нажатие кнопки (под нажатием понимается сигнал высокого или низкого уровня
//   на опрашиваемом порте/пине, в зависимости от конфигурации кнопки).
// - устраняет дребезг.
// - обеспечивает одновременное нажатие нескольких кнопок.
// - обеспечивает проверку долгого нажатия кнопки (врменной порог задается в конфигурации кнопки).
// - при ОТПУСКАНИИ нажатой кнопки вызывает обработчик, в котором можно реализовать логику обработки
//   нажатий кнопок.
// - содержит функцию автоматической инициализации портов, на которых опрашиваются кнопки.
// - безопасная отложенная инициализация портов, исключающая конфликты при создании глобальных объектов.
//
// При инициализации класса нужно передать указатель на функцию, которая будет
// возвращать текущее время в миллисекундах. Можно ипользовать функцию Sysclock.Millis
// из библиотеки SysClock или любую другую.
//
// Добавлена подержка Arduino-framework.
// Добавлен вызов callback при долгом удержании кнопки в момент превышения порога.
//------------------------------------------------------------------------------
#pragma once

#include <Logs.h>
#include <string.h>

#ifndef ARDUINO
#include <array>
#include <ch32Pins.hpp>
#include <ch32v00x_gpio.h>
#else
#include <Arduino.h>
#define PinName uint8_t
#define BitAction bool
#define Bit_RESET false
#define Bit_SET true
#define pinRead(x) digitalRead(x)
#endif

struct KeyConfig { // Конфигурация одной опрашиваемой кнопки
#ifndef ARDUINO
  PinName pinName;       // Пин, на котором опрашиваемая кнопка
  BitAction activeLevel; // Bit_RESET или Bit_SET: уровень, который считается нажатием
#else
  uint8_t pinName;  // Пин, на котором опрашиваемая кнопка
  bool activeLevel; // Bit_RESET или Bit_SET: уровень, который считается нажатием
#endif
  uint8_t id;          // Уникальный идентификатор кнопки.
  uint32_t holdTimeMs; // Порог долгого нажатия (мс)
#ifndef ARDUINO
  GPIOMode_TypeDef pinMode; // Режим пина
#else
  uint8_t pinMode; // Режим пина
#endif

  // Конструктор с дефолтным значением.
  // Решает все проблемы компилятора с агрегатной инициализацией.
#ifndef ARDUINO
  KeyConfig(PinName p, BitAction a, uint8_t i, uint32_t h, GPIOMode_TypeDef m = GPIO_Mode_IPU)
      : pinName(p), activeLevel(a), id(i), holdTimeMs(h), pinMode(m) {}
#else
  KeyConfig(uint8_t p, bool a, uint8_t i, uint32_t h, uint8_t m = INPUT_PULLUP)
      : pinName(p), activeLevel(a), id(i), holdTimeMs(h), pinMode(m) {}
#endif
};

// Класс для передачи параметров в обработчик нажатия кнопки.
class KeyEvent {
  public:
  uint8_t id;             // Уникальный идентификатор кнопки.
  bool isLongPress;       // Флаг долгого нажатия
  uint32_t pressDuration; // Фактическое время удержания
};

struct KeyStatus {        // Структура для запроса состояний кнопок
  uint8_t id;             // Уникальный идентификатор кнопки
  bool isPressed;         // устойчивое состояние (после debounce)
  bool isLongPress;       // удерживается дольше holdTimeMs
  uint32_t pressDuration; // если pressed == true
};

// Обработчик нажатий. Вызывается для каждой нажатой кнопки, т.е. если одновременно нажаты
// несколько кнопок, то обработчик будет вызван для каждой нажатой кнопки.
using KeyCallback = void (*)(const KeyEvent &);

template <size_t N>
class Keyboard {
  private:
  // Создаем сразу массив для состояний всех кнопок и его будем по запросу
  // заполнять и возвращать (для не-ардуино).
#ifndef ARDUINO
  std::array<KeyStatus, N> statuses_;
#else
  KeyStatus statuses[N];
#endif
  public:
  // Явно запретим copy/move экземпляра класса
  Keyboard(const Keyboard &) = delete;
  Keyboard &operator=(const Keyboard &) = delete;

  // Конструктор
  Keyboard(const KeyConfig (&keys)[N], uint32_t (*getMillis)(), bool autoInit = true)
      : m_keys(keys), m_getMillis(getMillis), m_autoInit(autoInit) {
    // Конструктор безопасен для глобальных объектов
  }

  // Явная инициализация пинов. Безопасно вызывать многократно.
  void begin() {
    if (!m_pinsInitialized) {
      for (size_t i = 0; i < N; ++i) {
#ifdef ARDUINO
        // Для Arduino: строгое приведение нашего enum class к uint8_t,
        // ::pinMode гарантирует вызов глобальной функции Arduino, а не метода класса
        ::pinMode(m_keys[i].pinName, static_cast<uint8_t>(m_keys[i].pinMode));
#else
        pinMode(m_keys[i].pinName, m_keys[i].pinMode);
#endif
      }
      m_pinsInitialized = true;
    }
  }

  bool update(); // Функция опроса и обновления состояния кнопок. Должна вызываться максимально часто (не реже интервала DEBOUNCE).
  void setDebounce(uint32_t debounceMs) { m_debounceMs = debounceMs; };
  void setCallback(KeyCallback cb) { m_callback = cb; }
  void setLongPressCallback(KeyCallback cb) { m_longPressCallback = cb; }

  bool isPressed(uint8_t keyId) const {
    for (size_t i = 0; i < N; ++i) {
      if (m_keys[i].id == keyId) {
        return m_states[i].pressed;
      }
    }
    return false;
  }

  // Очистить состояние кнопок
  void clear() {
    for (size_t i = 0; i < N; ++i) {
      m_states[i].pressed = false;
      m_states[i].pressTime = 0;
      m_states[i].longPressFired = false;
    }
    lastRead = 0;
  }

#ifndef ARDUINO
  // Функция возвращает статус всех опрашиваемых кнопок
  std::array<KeyStatus, N> getStatus() {
    uint32_t now = m_getMillis();
    for (uint8_t i = 0; i < statuses_.size(); ++i) {
      statuses_[i].id = m_keys[i].id;
      statuses_[i].isPressed = m_states[i].pressed;
      if (m_states[i].pressed) {
        statuses_[i].pressDuration = now - m_states[i].pressTime;
        statuses_[i].isLongPress = (statuses_[i].pressDuration >= m_keys[i].holdTimeMs);
      } else {
        statuses_[i].pressDuration = 0;
        statuses_[i].isLongPress = false;
      }
    }
    return statuses_;
  }
#endif

  // Функция возвращает статус всех опрашиваемых кнопок
  // Аналог предыдущей функции, но заполняет данными полученный в параметре массив.
  // Менее удобная, но мало-ли.
  void getStatus(KeyStatus (&out)[N]) const {
    uint32_t now = m_getMillis();
    for (size_t i = 0; i < N; ++i) {
      out[i].id = m_keys[i].id;
      out[i].isPressed = m_states[i].pressed;
      if (m_states[i].pressed) {
        out[i].pressDuration = now - m_states[i].pressTime;
        out[i].isLongPress = (out[i].pressDuration >= m_keys[i].holdTimeMs);
      } else {
        out[i].pressDuration = 0;
        out[i].isLongPress = false;
      }
    }
  }

  private:
  struct KeyState {              // Состояние одной кнопки
    bool pressed;                // Предыдущее состояние
    uint32_t pressTime;          // Момент нажатия
    bool longPressFired = false; // Флаг вызова обработчика долгого нажатия
  };

  const KeyConfig *m_keys;                   // Указатель на массив конфигурации кнопок
  volatile KeyState m_states[N] = {};        // Массив состояний опрашиваемых кнопок
  uint32_t (*m_getMillis)();                 // Функция получения текущего времени
  KeyCallback m_callback = nullptr;          // Обработчик нажатий
  KeyCallback m_longPressCallback = nullptr; // Обработчик долгого нажатия
  uint32_t m_debounceMs = 20;                // Задержка антидребезга в ms.
  volatile uint32_t lastRead = 0;            // Время последнего опроса клавиатуры

  // Поля для управления инициализацией
  bool m_autoInit;
  bool m_pinsInitialized = false;
};

//==============================================================================
// Функция опроса и обновления состояния кнопок.
// При обнаружении отпускания нажатой кнопки вызывается обработчик нажатий, если
// он установлен.
// Возвращает true, если в процессе вызова было изменено состояние любой клавиши.
//------------------------------------------------------------------------------
template <size_t N>
bool Keyboard<N>::update() {
  // Ленивая инициализация: безопасно и прозрачно для пользователя
  if (m_autoInit && !m_pinsInitialized) {
    begin();
  }

  bool anyKeyChanged = false;

  uint32_t now = m_getMillis();
  if (now - lastRead < m_debounceMs) // Опрашиваем клавиатуру с периодичностью подавления дребезга
    return false;
  lastRead = now;

  // Логика опроса клавиатуры:
  // Проходим по списку клавиш и читаем состояние каждой. Если клавиша не нажата (т.е. отпущена),
  // проверяем ее состояние в предыдущем опросе. Если оно изменилось, значит действительно,
  // клавиша была нажата и отпущена. Значит ее код нужно вернуть.
  for (size_t i = 0; i < N; ++i) { // Перебираем все кнопки
    // Чтение текущего состояния в терминах нажата/отпущена
    bool raw = (pinRead(m_keys[i].pinName) == m_keys[i].activeLevel);
    // Текущее состояние - нажата, а предыдущее - не нажата, фиксируем факт первого нажатия
    if (raw && !m_states[i].pressed) {
      m_states[i].pressed = raw;          // Фиксируем факт нажатия
      m_states[i].pressTime = now;        // и время нажатия
      m_states[i].longPressFired = false; // сброс при новом нажатии
      anyKeyChanged = true;
      continue; // К следующей кнопке
    }

    // Кнопка удерживается — проверяем порог long press
    if (raw && m_states[i].pressed && !m_states[i].longPressFired) {
      uint32_t duration = now - m_states[i].pressTime;
      if (duration >= m_keys[i].holdTimeMs) {
        m_states[i].longPressFired = true;
        if (m_longPressCallback) {
          m_longPressCallback({m_keys[i].id, true, duration});
        }
      }
    }

    // Была нажата, но сейчас отпущена
    if (!raw && m_states[i].pressed) {
      m_states[i].pressed = raw;                        // Фиксируем факт отпускания
      uint32_t duration = now - m_states[i].pressTime;  // Время удержания
      bool isLong = (duration >= m_keys[i].holdTimeMs); // Флаг долгого нажатия
      anyKeyChanged = true;
      if (m_callback) {
        m_callback({m_keys[i].id, isLong, duration});
      }
      continue; // К следующей кнопке
    }
  }
  return anyKeyChanged;
};
