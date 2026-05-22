#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <Keypad.h>

// ======================================================
// SISTEMA DE ACCESO CON TIMER E INTERRUPCIONES
// Arduino Mega 2560
// Timer1: refresco de displays cada 1 ms
// Interrupcion externa: sensor IR en pin 2
// ======================================================

// LCD I2C
LiquidCrystal_I2C lcd(0x20, 16, 2);

// TECLADO 4x4
const byte FILAS = 4;
const byte COLUMNAS = 4;

char teclas[FILAS][COLUMNAS] = {
  {'1', '2', '3', 'A'},
  {'4', '5', '6', 'B'},
  {'7', '8', '9', 'C'},
  {'*', '0', '#', 'D'}
};

byte pinesFilas[FILAS] = {27, 28, 29, 30};
byte pinesColumnas[COLUMNAS] = {23, 24, 25, 26};

Keypad teclado = Keypad(makeKeymap(teclas), pinesFilas, pinesColumnas, FILAS, COLUMNAS);

// BUZZER
const int PIN_BUZZER = 7;

// SENSOR INFRARROJO
const int PIN_SENSOR_IR = 2;
const int SENSOR_IR_ACTIVO = LOW;
const unsigned long TIEMPO_ANTIRREBOTE_IR = 1200;

// MOTORES
const int MOTOR_DIR = 12;
const int MOTOR_BRAKE = 9;

const int MOTOR_PWM_ENTRADA = 5;
const int MOTOR_PWM_SALIDA  = 6;

const int VELOCIDAD_MOTOR = 255;

// TEMPORIZACIONES DE PUERTA
const unsigned long TIEMPO_ABRIR_MS   = 5000;
const unsigned long TIEMPO_ESPERA_MS  = 10000;
const unsigned long TIEMPO_CERRAR_MS  = 5000;

// DISPLAYS 7 SEGMENTOS
const int segmentos[7] = {34, 35, 36, 37, 38, 39, 40};
const int displays[2] = {46, 47};

// Tabla catodo comun: a, b, c, d, e, f, g
const byte numeros[10][7] = {
  {1,1,1,1,1,1,0}, // 0
  {0,1,1,0,0,0,0}, // 1
  {1,1,0,1,1,0,1}, // 2
  {1,1,1,1,0,0,1}, // 3
  {0,1,1,0,0,1,1}, // 4
  {1,0,1,1,0,1,1}, // 5
  {1,0,1,1,1,1,1}, // 6
  {1,1,1,0,0,0,0}, // 7
  {1,1,1,1,1,1,1}, // 8
  {1,1,1,1,0,1,1}  // 9
};

bool SEGMENTOS_INVERTIDOS = false;
bool DISPLAYS_INVERTIDOS = false;

// VARIABLES DE INTERRUPCION
volatile unsigned long ticksMs = 0;
volatile byte valorDisplay = 0;
volatile bool banderaIR = false;

// VARIABLES DEL SISTEMA
const char claveCorrecta[] = "123";
char claveIngresada[4] = "";
byte indiceClave = 0;

int usuariosIngresan = 0;
int usuariosSalen = 0;
int usuariosDentro = 0;
int usuariosInfiltrados = 0;

bool esperandoClave = false;
bool sensorIRBloqueado = false;
unsigned long ultimoTiempoIR = 0;

bool mensajeTemporalActivo = false;
unsigned long finMensajeTemporal = 0;

// ESTADOS DE PUERTA
enum EstadoPuerta {
  PUERTA_IDLE,
  ENTRADA_ABRIENDO,
  ENTRADA_ESPERANDO,
  ENTRADA_CERRANDO,
  SALIDA_ABRIENDO,
  SALIDA_ESPERANDO,
  SALIDA_CERRANDO
};

EstadoPuerta estadoPuerta = PUERTA_IDLE;
unsigned long inicioEstadoPuerta = 0;

// PROTOTIPOS
void configurarTimer1_1ms();
void isrSensorIR();
unsigned long obtenerTicks();

void configurarDisplays();
void apagarDisplays();
void apagarSegmentos();
void cargarNumero(byte numero);
void activarDisplay(byte numeroDisplay);
void refrescarDisplayISR();

void configurarMotores();
void motorHorario(int pinPWM);
void motorAntihorario(int pinPWM);
void detenerMotores();

void procesarTeclaMenu(char tecla);
void iniciarProcesoIngreso();
void procesarTeclaClave(char tecla);
void mostrarClaveOculta();
void validarClave();

void revisarBanderaIR();
void calcularUsuariosDentro();
void actualizarValorDisplay();
void mostrarConteo();
void mostrarMensajeTemporal(const char *linea1, const char *linea2, unsigned long tiempoMs);
void actualizarLCDTemporal();

void iniciarPuertaEntrada();
void iniciarPuertaSalida();
void actualizarPuerta();

void apagarBuzzer();
void sonidoClaveCorrecta();
void sonidoClaveIncorrecta();
void sonidoSensorIR();
void reiniciarSistema();

// ======================================================
// SETUP
// ======================================================
void setup() {
  Serial.begin(9600);

  pinMode(PIN_BUZZER, OUTPUT);
  apagarBuzzer();

  pinMode(PIN_SENSOR_IR, INPUT);

  lcd.begin(16, 2);
  lcd.backlight();

  configurarMotores();
  configurarDisplays();
  detenerMotores();

  actualizarValorDisplay();

  // Interrupcion externa para sensor IR
  if (SENSOR_IR_ACTIVO == LOW) {
    attachInterrupt(digitalPinToInterrupt(PIN_SENSOR_IR), isrSensorIR, FALLING);
  } else {
    attachInterrupt(digitalPinToInterrupt(PIN_SENSOR_IR), isrSensorIR, RISING);
  }

  // Timer1 cada 1 ms
  configurarTimer1_1ms();

  mostrarMensajeTemporal("Sistema Acceso", "Con ISR+Timer", 2000);

  Serial.println("Sistema listo");
  Serial.println("A = Ingreso con clave");
  Serial.println("B = Salida");
  Serial.println("D = Reset");
}

// ======================================================
// LOOP PRINCIPAL
// ======================================================
void loop() {
  revisarBanderaIR();
  actualizarPuerta();
  actualizarLCDTemporal();

  char tecla = teclado.getKey();

  if (tecla) {
    Serial.print("Tecla: ");
    Serial.println(tecla);

    if (esperandoClave) {
      procesarTeclaClave(tecla);
    } else if (estadoPuerta == PUERTA_IDLE) {
      procesarTeclaMenu(tecla);
    }
  }
}

// ======================================================
// TIMER1 - INTERRUPCION CADA 1 ms
// ======================================================
void configurarTimer1_1ms() {
  noInterrupts();

  TCCR1A = 0;
  TCCR1B = 0;
  TCNT1  = 0;

  OCR1A = 249;

  TCCR1B |= (1 << WGM12);
  TCCR1B |= (1 << CS11) | (1 << CS10);
  TIMSK1 |= (1 << OCIE1A);

  interrupts();
}

ISR(TIMER1_COMPA_vect) {
  ticksMs++;
  refrescarDisplayISR();
}

// ======================================================
// INTERRUPCION SENSOR IR
// ======================================================
void isrSensorIR() {
  banderaIR = true;
}

unsigned long obtenerTicks() {
  unsigned long copia;

  noInterrupts();
  copia = ticksMs;
  interrupts();

  return copia;
}

// ======================================================
// MENU PRINCIPAL
// ======================================================
void procesarTeclaMenu(char tecla) {
  if (tecla == 'A') {
    iniciarProcesoIngreso();
  } 
  else if (tecla == 'B') {
    iniciarPuertaSalida();
  } 
  else if (tecla == 'D') {
    reiniciarSistema();
  } 
  else {
    mostrarMensajeTemporal("A: Ingreso", "B: Salida D:Rst", 1500);
  }
}

// ======================================================
// INGRESO CON CLAVE
// ======================================================
void iniciarProcesoIngreso() {
  esperandoClave = true;
  indiceClave = 0;
  claveIngresada[0] = '\0';
  apagarBuzzer();

  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Ingrese clave:");
  lcd.setCursor(0, 1);
  lcd.print("_ _ _");
}

void procesarTeclaClave(char tecla) {
  apagarBuzzer();

  if (tecla >= '0' && tecla <= '9') {
    if (indiceClave < 3) {
      claveIngresada[indiceClave] = tecla;
      indiceClave++;
      claveIngresada[indiceClave] = '\0';
      mostrarClaveOculta();
    }

    if (indiceClave == 3) {
      validarClave();
    }
  } 
  else if (tecla == '*') {
    indiceClave = 0;
    claveIngresada[0] = '\0';

    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Ingrese clave:");
    lcd.setCursor(0, 1);
    lcd.print("_ _ _");
  } 
  else if (tecla == '#') {
    if (indiceClave == 3) {
      validarClave();
    } else {
      mostrarMensajeTemporal("Clave incompleta", "Ingrese 3 dig.", 1500);
      lcd.setCursor(0, 0);
      lcd.print("Ingrese clave:");
      mostrarClaveOculta();
    }
  } 
  else if (tecla == 'D') {
    esperandoClave = false;
    indiceClave = 0;
    claveIngresada[0] = '\0';
    apagarBuzzer();
    mostrarConteo();
  } 
  else {
    mostrarMensajeTemporal("Solo numeros", "Use 0-9,* o #", 1200);
  }
}

void mostrarClaveOculta() {
  lcd.setCursor(0, 1);
  lcd.print("                ");
  lcd.setCursor(0, 1);

  for (byte i = 0; i < indiceClave; i++) {
    lcd.print("* ");
  }

  for (byte i = indiceClave; i < 3; i++) {
    lcd.print("_ ");
  }
}

void validarClave() {
  esperandoClave = false;

  if (strcmp(claveIngresada, claveCorrecta) == 0) {
    usuariosIngresan++;
    calcularUsuariosDentro();
    actualizarValorDisplay();

    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Clave correcta");
    lcd.setCursor(0, 1);
    lcd.print("Acceso valido");

    sonidoClaveCorrecta();
    iniciarPuertaEntrada();
  } 
  else {
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Clave incorrecta");
    lcd.setCursor(0, 1);
    lcd.print("Vuelva intentar");

    sonidoClaveIncorrecta();
    mostrarMensajeTemporal("Clave incorrecta", "Vuelva intentar", 1600);
  }

  indiceClave = 0;
  claveIngresada[0] = '\0';
}

// ======================================================
// SENSOR IR
// ======================================================
void revisarBanderaIR() {
  unsigned long ahora = obtenerTicks();

  /*
    Primero revisamos si el sensor ya dejó de detectar.
    Solo cuando se libera, permitimos una nueva detección.
  */
  if (digitalRead(PIN_SENSOR_IR) != SENSOR_IR_ACTIVO) {
    sensorIRBloqueado = false;
  }

  /*
    Si no hubo interrupción del sensor, no hacemos nada.
  */
  if (!banderaIR) {
    return;
  }

  /*
    Limpiamos la bandera de interrupción.
  */
  noInterrupts();
  banderaIR = false;
  interrupts();

  /*
    Si la puerta está abriendo, esperando o cerrando,
    no contamos al sensor IR.
  */
  if (estadoPuerta != PUERTA_IDLE) {
    return;
  }

  /*
    Si el sensor sigue bloqueado, no volvemos a contar.
    Esto evita que una sola persona cuente muchas veces.
  */
  if (sensorIRBloqueado) {
    return;
  }

  /*
    Antirrebote por tiempo.
  */
  if (ahora - ultimoTiempoIR < TIEMPO_ANTIRREBOTE_IR) {
    return;
  }

  /*
    Confirmamos que el sensor realmente esté activo.
  */
  if (digitalRead(PIN_SENSOR_IR) == SENSOR_IR_ACTIVO) {
    sensorIRBloqueado = true;
    ultimoTiempoIR = ahora;

    usuariosInfiltrados++;
    usuariosIngresan++;

    calcularUsuariosDentro();
    actualizarValorDisplay();

    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("ALERTA IR");
    lcd.setCursor(0, 1);
    lcd.print("Infiltrado +1");

    Serial.println("ALERTA: Persona detectada por IR");
    Serial.print("Infiltrados: ");
    Serial.println(usuariosInfiltrados);
    Serial.print("Usuarios dentro: ");
    Serial.println(usuariosDentro);

    sonidoSensorIR();

    mostrarMensajeTemporal("ALERTA IR", "Infiltrado +1", 1200);
  }
}

// ======================================================
// CONTEO
// ======================================================
void calcularUsuariosDentro() {
  usuariosDentro = usuariosIngresan - usuariosSalen;

  if (usuariosDentro < 0) {
    usuariosDentro = 0;
  }
}

void actualizarValorDisplay() {
  calcularUsuariosDentro();

  int valor = usuariosDentro;

  if (valor < 0) valor = 0;
  if (valor > 99) valor = 99;

  noInterrupts();
  valorDisplay = (byte)valor;
  interrupts();
}

void mostrarConteo() {
  calcularUsuariosDentro();
  actualizarValorDisplay();

  lcd.clear();

  lcd.setCursor(0, 0);
  lcd.print("In:");
  lcd.print(usuariosIngresan);

  lcd.setCursor(8, 0);
  lcd.print("Out:");
  lcd.print(usuariosSalen);

  lcd.setCursor(0, 1);
  lcd.print("Dentro:");
  lcd.print(usuariosDentro);

  mensajeTemporalActivo = false;
}

void mostrarMensajeTemporal(const char *linea1, const char *linea2, unsigned long tiempoMs) {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(linea1);
  lcd.setCursor(0, 1);
  lcd.print(linea2);

  finMensajeTemporal = obtenerTicks() + tiempoMs;
  mensajeTemporalActivo = true;
}

void actualizarLCDTemporal() {
  if (mensajeTemporalActivo && (long)(obtenerTicks() - finMensajeTemporal) >= 0) {
    mostrarConteo();
  }
}

// ======================================================
// DISPLAYS
// ======================================================
void configurarDisplays() {
  for (byte i = 0; i < 7; i++) {
    pinMode(segmentos[i], OUTPUT);
  }

  for (byte i = 0; i < 2; i++) {
    pinMode(displays[i], OUTPUT);
  }

  apagarDisplays();
  apagarSegmentos();
}

void refrescarDisplayISR() {
  static byte displayActual = 0;
  static byte divisor = 0;

  divisor++;

  if (divisor < 3) {
    return;
  }

  divisor = 0;

  byte valor = valorDisplay;
  byte decenas = (valor / 10) % 10;
  byte unidades = valor % 10;
  byte digito = (displayActual == 0) ? decenas : unidades;

  apagarDisplays();
  cargarNumero(digito);
  activarDisplay(displayActual);

  displayActual++;

  if (displayActual >= 2) {
    displayActual = 0;
  }
}

void cargarNumero(byte numero) {
  for (byte i = 0; i < 7; i++) {
    byte estado = numeros[numero][i];

    if (SEGMENTOS_INVERTIDOS) {
      estado = !estado;
    }

    digitalWrite(segmentos[i], estado);
  }
}

void activarDisplay(byte numeroDisplay) {
  if (DISPLAYS_INVERTIDOS) {
    digitalWrite(displays[numeroDisplay], LOW);
  } else {
    digitalWrite(displays[numeroDisplay], HIGH);
  }
}

void apagarDisplays() {
  for (byte i = 0; i < 2; i++) {
    if (DISPLAYS_INVERTIDOS) {
      digitalWrite(displays[i], HIGH);
    } else {
      digitalWrite(displays[i], LOW);
    }
  }
}

void apagarSegmentos() {
  for (byte i = 0; i < 7; i++) {
    if (SEGMENTOS_INVERTIDOS) {
      digitalWrite(segmentos[i], HIGH);
    } else {
      digitalWrite(segmentos[i], LOW);
    }
  }
}

// ======================================================
// MOTORES Y TEMPORIZACIONES
// ======================================================
void configurarMotores() {
  pinMode(MOTOR_DIR, OUTPUT);
  pinMode(MOTOR_BRAKE, OUTPUT);
  pinMode(MOTOR_PWM_ENTRADA, OUTPUT);
  pinMode(MOTOR_PWM_SALIDA, OUTPUT);
}

void iniciarPuertaEntrada() {
  estadoPuerta = ENTRADA_ABRIENDO;
  inicioEstadoPuerta = obtenerTicks();

  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Entrada abre");
  lcd.setCursor(0, 1);
  lcd.print("Motor horario");

  motorHorario(MOTOR_PWM_ENTRADA);
}

void iniciarPuertaSalida() {
  calcularUsuariosDentro();

  if (usuariosDentro <= 0) {
    mostrarMensajeTemporal("No hay usuarios", "Dentro area", 2000);
    return;
  }

  usuariosSalen++;
  calcularUsuariosDentro();
  actualizarValorDisplay();

  estadoPuerta = SALIDA_ABRIENDO;
  inicioEstadoPuerta = obtenerTicks();

  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Salida abre");
  lcd.setCursor(0, 1);
  lcd.print("Motor horario");

  motorHorario(MOTOR_PWM_SALIDA);
}

void actualizarPuerta() {
  if (estadoPuerta == PUERTA_IDLE) {
    return;
  }

  unsigned long ahora = obtenerTicks();
  unsigned long transcurrido = ahora - inicioEstadoPuerta;

  switch (estadoPuerta) {
    case ENTRADA_ABRIENDO:
      if (transcurrido >= TIEMPO_ABRIR_MS) {
        detenerMotores();
        estadoPuerta = ENTRADA_ESPERANDO;
        inicioEstadoPuerta = ahora;

        lcd.clear();
        lcd.setCursor(0, 0);
        lcd.print("Entrada abierta");
        lcd.setCursor(0, 1);
        lcd.print("Espera 10 seg");
      }
      break;

    case ENTRADA_ESPERANDO:
      if (transcurrido >= TIEMPO_ESPERA_MS) {
        estadoPuerta = ENTRADA_CERRANDO;
        inicioEstadoPuerta = ahora;

        lcd.clear();
        lcd.setCursor(0, 0);
        lcd.print("Entrada cierra");
        lcd.setCursor(0, 1);
        lcd.print("Motor antihor.");

        motorAntihorario(MOTOR_PWM_ENTRADA);
      }
      break;

    case ENTRADA_CERRANDO:
      if (transcurrido >= TIEMPO_CERRAR_MS) {
        detenerMotores();
        estadoPuerta = PUERTA_IDLE;
        mostrarMensajeTemporal("Entrada lista", "Proceso OK", 1500);
      }
      break;

    case SALIDA_ABRIENDO:
      if (transcurrido >= TIEMPO_ABRIR_MS) {
        detenerMotores();
        estadoPuerta = SALIDA_ESPERANDO;
        inicioEstadoPuerta = ahora;

        lcd.clear();
        lcd.setCursor(0, 0);
        lcd.print("Salida abierta");
        lcd.setCursor(0, 1);
        lcd.print("Espera 10 seg");
      }
      break;

    case SALIDA_ESPERANDO:
      if (transcurrido >= TIEMPO_ESPERA_MS) {
        estadoPuerta = SALIDA_CERRANDO;
        inicioEstadoPuerta = ahora;

        lcd.clear();
        lcd.setCursor(0, 0);
        lcd.print("Salida cierra");
        lcd.setCursor(0, 1);
        lcd.print("Motor antihor.");

        motorAntihorario(MOTOR_PWM_SALIDA);
      }
      break;

    case SALIDA_CERRANDO:
      if (transcurrido >= TIEMPO_CERRAR_MS) {
        detenerMotores();
        estadoPuerta = PUERTA_IDLE;
        mostrarMensajeTemporal("Salida lista", "Proceso OK", 1500);
      }
      break;

    default:
      detenerMotores();
      estadoPuerta = PUERTA_IDLE;
      break;
  }
}

void motorHorario(int pinPWM) {
  detenerMotores();

  digitalWrite(MOTOR_BRAKE, LOW);
  digitalWrite(MOTOR_DIR, HIGH);
  analogWrite(pinPWM, VELOCIDAD_MOTOR);
}

void motorAntihorario(int pinPWM) {
  detenerMotores();

  digitalWrite(MOTOR_BRAKE, LOW);
  digitalWrite(MOTOR_DIR, LOW);
  analogWrite(pinPWM, VELOCIDAD_MOTOR);
}

void detenerMotores() {
  analogWrite(MOTOR_PWM_ENTRADA, 0);
  analogWrite(MOTOR_PWM_SALIDA, 0);
  digitalWrite(MOTOR_BRAKE, LOW);
}

// ======================================================
// BUZZER
// ======================================================
void apagarBuzzer() {
  noTone(PIN_BUZZER);
  digitalWrite(PIN_BUZZER, LOW);
}

void sonidoClaveCorrecta() {
  tone(PIN_BUZZER, 523, 80);   
  delay(100);
  tone(PIN_BUZZER, 659, 80);   
  delay(100);
  tone(PIN_BUZZER, 784, 80);   
  delay(100);
  tone(PIN_BUZZER, 1047, 120); 
  delay(140);
  apagarBuzzer();
}

void sonidoClaveIncorrecta() {
  tone(PIN_BUZZER, 784, 120); 
  delay(150);
  tone(PIN_BUZZER, 659, 120); 
  delay(150);
  tone(PIN_BUZZER, 523, 180); 
  delay(220);
  tone(PIN_BUZZER, 262, 300); 
  delay(340);
  apagarBuzzer();
}

void sonidoSensorIR() {
  tone(PIN_BUZZER, 1800, 70); 
  delay(110);
  tone(PIN_BUZZER, 1800, 70); 
  delay(110);
  tone(PIN_BUZZER, 2200, 90); 
  delay(130);
  tone(PIN_BUZZER, 1500, 130); 
  delay(160);
  apagarBuzzer();
}

// ======================================================
// RESET
// ======================================================
void reiniciarSistema() {
  usuariosIngresan = 0;
  usuariosSalen = 0;
  usuariosDentro = 0;
  usuariosInfiltrados = 0;

  indiceClave = 0;
  claveIngresada[0] = '\0';

  esperandoClave = false;
  sensorIRBloqueado = false;

  noInterrupts();
  banderaIR = false;
  interrupts();

  estadoPuerta = PUERTA_IDLE;

  detenerMotores();
  apagarBuzzer();
  actualizarValorDisplay();

  mostrarMensajeTemporal("Sistema", "Reiniciado", 1500);
}