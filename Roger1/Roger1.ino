/*
  Merged sketch: original code + robust call & SOS handling
  - GPS read/parsing kept from original
  - Call flow replaced with monitored non-blocking routine
  - SOS uses prompt wait before sending SMS (with timeout)
  - gsm.find() uses mutable char arrays to avoid const issues
  - Debug option to echo modem output to Serial Monitor
*/

#include <SoftwareSerial.h>
#include <LiquidCrystal.h>

SoftwareSerial gsm(9, 10); // GSM module: RX=D9, TX=D10

LiquidCrystal lcd(2,3,4,5,6,7);

int calltemp = 0;
int pos = 0;
int GP = 0;
int calling = 0;
int temp=0,i=0;
char str[15];
String readString;

#define agps  A0
#define callRX A1  
#define call1 A2
#define call2 A3
#define sos A4
#define relay A5
#define RFRX 12
#define RFTX 11
#define buzz 8     

int K=0,J=0;
int  gps_status=0;
float latitude=0; 
float logitude=0;                       
String Speed="";
String gpsString="";
char *test="$GPRMC";

// Debug options
bool DEBUG_MODE = true;            // print modem replies to Serial
bool TRY_WITH_SEMICOLON = true;    // try dialing with semicolon first

// mutable tags for gsm.find()
char locTag[] = "#LOCATION";
char ringTag[] = "RING";

// Forward declarations (some functions are below)
void get_gps();
void show_coordinate();
void gpsEvent();
void coordinate2dec();
void sms1();
void sos1();
void sos2();
void serialPrint();
void TRI();
void TRI2();
void serialEvent();
void call();

// ----------------- Helpers for improved call handling -----------------

// Echo any available modem bytes to hardware Serial (for debug)
void dumpGsmToSerial() {
  if (!DEBUG_MODE) return;
  while (gsm.available()) {
    int c = gsm.read();
    Serial.write(c);
  }
}

// Monitor modem for call status and button release.
// Returns true if we should hang up (call was active and user released or we saw CONNECT).
// Returns false if modem already reported end/failure.
bool monitorOutgoingCall(int buttonPin, unsigned long maxMillis) {
  unsigned long start = millis();
  bool seenConnect = false;

  while (millis() - start < maxMillis) {
    // keep parsing GPS serial (your original blocking GPS runs when asked; here we just keep things responsive)
    // We intentionally do NOT call get_gps() here because your get_gps() is blocking; instead keep other handlers responsive
    dumpGsmToSerial();

    // Check modem tokens
    if (gsm.find((char*)"NO CARRIER")) { if (DEBUG_MODE) Serial.println(F("\n<< Modem: NO CARRIER")); return false; }
    if (gsm.find((char*)"BUSY"))       { if (DEBUG_MODE) Serial.println(F("\n<< Modem: BUSY")); return false; }
    if (gsm.find((char*)"NO DIALTONE")){ if (DEBUG_MODE) Serial.println(F("\n<< Modem: NO DIALTONE")); return false; }
    if (gsm.find((char*)"NO ANSWER"))  { if (DEBUG_MODE) Serial.println(F("\n<< Modem: NO ANSWER")); return false; }
    if (gsm.find((char*)"ERROR"))      { if (DEBUG_MODE) Serial.println(F("\n<< Modem: ERROR")); return false; }
    if (gsm.find((char*)"CONNECT"))    { seenConnect = true; if (DEBUG_MODE) Serial.println(F("\n<< Modem: CONNECT")); }

    // user released button => request hangup (if connected)
    if (digitalRead(buttonPin) == HIGH) {
      if (seenConnect) return true;
      else return false; // user released before connect
    }

    delay(30);
  }
  // timed out; return whether we saw CONNECT
  return seenConnect;
}

// Start an outgoing call and monitor it. This wrapper uses monitorOutgoingCall and sends ATH only when appropriate.
void startOutgoingCallForButton(const char *number, int buttonPin) {
  // try dialing with semicolon or without based on flag
  if (TRY_WITH_SEMICOLON) {
    gsm.print("ATD"); gsm.print(number); gsm.println(";");
    if (DEBUG_MODE) { Serial.print(F("\n>> Sent: ATD")); Serial.print(number); Serial.println(";"); }
  } else {
    gsm.print("ATD"); gsm.print(number); gsm.println();
    if (DEBUG_MODE) { Serial.print(F("\n>> Sent: ATD")); Serial.print(number); Serial.println(); }
  }

  bool stayedActive = monitorOutgoingCall(buttonPin, 60000UL); // monitor up to 60s

  if (stayedActive) {
    // user released or we saw CONNECT -> send hangup
    gsm.println("ATH");
    if (DEBUG_MODE) Serial.println(F("\n>> Sent: ATH"));
  } else {
    // Modem likely already ended or never connected: consume any remaining bytes
    if (DEBUG_MODE) Serial.println(F("\n>> Call ended or failed (no ATH sent)"));
    delay(50);
    while (gsm.available()) gsm.read();
  }
}

// ----------------- End call helpers -----------------------------------


// ----------------- Original initModule (with char* res) ---------------
void initModule(String cmd, char *res, int t)
{
  while (1)
  {
    Serial.println(cmd);
    gsm.println(cmd);
    delay(100);
    while (gsm.available() > 0)
    {
      if (gsm.find(res))
      {
        Serial.println(res);
        delay(t);
        return;
      }
      else
      {
        Serial.println("Error");
      }
    }
    delay(t);
  }
}

// ----------------- Setup ------------------------------------------------
void setup()
{
  pinMode(buzz, OUTPUT);
  pinMode(relay, OUTPUT);
  pinMode(agps, INPUT_PULLUP);
  pinMode(call1, INPUT_PULLUP);
  pinMode(call2, INPUT_PULLUP);
  pinMode(sos, INPUT_PULLUP);
  pinMode(RFRX, INPUT_PULLUP);
  pinMode(RFTX, OUTPUT);

  gsm.begin(9600);
  Serial.begin(9600);

  lcd.begin(16, 2);
  delay(2000);
  lcd.clear();
  lcd.print("Initializing");
  lcd.setCursor(0, 1);
  lcd.print("Please Wait...");
  delay(1000);

  Serial.println("Initializing....");
  initModule("AT",(char*)"OK",1000);

  lcd.clear();
  lcd.print("Initializing");
  lcd.setCursor(0,1);
  lcd.print("MODULE CONNECTED");
  delay(1000);
  initModule("ATE1",(char*)"OK",1000);
  initModule("AT+CPIN?",(char*)"READY",1000);

  lcd.clear();
  lcd.print("Initializing");
  lcd.setCursor(0,1);
  lcd.print("NETWORK FOUND");
  delay(1000);

  initModule("AT+CMGF=1",(char*)"OK",1000);
  initModule("AT+CNMI=2,2,0,0,0",(char*)"OK",1000);

  lcd.clear();
  lcd.print("Initialized");
  lcd.setCursor(0, 1);
  lcd.print("Successfully");
  delay(1000);
  lcd.clear();

  lcd.print("Waiting For GPS");
  lcd.setCursor(0, 1);
  lcd.print("     Signal    ");
  delay(1000);

  if (digitalRead(agps) == 0)
  {
    GP=1;
    get_gps();
    show_coordinate();
    delay(2000);
    lcd.clear();
    lcd.print("GPS is Ready");
    lcd.setCursor(0, 1);
    lcd.print("System Ready");
    delay(2000);
  }
  else
  {  
    GP=0;
    lcd.clear();
    lcd.print("system ready");
    lcd.setCursor(0, 1);
    lcd.print("without GPS");
    delay(2000);
  }

  gsm.println("AT+CRSL=100");
  gsm.println("AT+CMIC=8");  
  gsm.println("AT+CLVL=100");
}

// ----------------- Loop -------------------------------------------------
void loop()
{
  // keep echoing modem replies (useful when DEBUG_MODE true)
  dumpGsmToSerial();

  call();
  serialEvent(); 

  if(digitalRead(sos)==0)
  {
    if (GP==1)
    {
      get_gps();
      show_coordinate();
    }
    lcd.clear();
    lcd.print("NEED HELP");
    lcd.setCursor(0,1);
    lcd.print("SOS ACTIVE ");
    sos1();                // robust sos (will wait for '>' prompt)
    delay(1000);
    lcd.print("Sending SMS.... ");
    delay(1500);
    lcd.clear();
    lcd.print("System call..... ");
    delay(1500); 
    Serial.println("System Ready..");

    // Use monitored call routine instead of blind delay+ATH
    startOutgoingCallForButton("+916263211405", call2); // call base number (call2 button used for monitoring)
    // after return we show call ended
    lcd.clear();
    lcd.print("CALL ENDED");
    delay(1000);
  }
  else if(digitalRead(call1)==0)
  {
    lcd.clear();
    lcd.print("CALLING ON......");
    lcd.setCursor(0,1);
    lcd.print("  ROGER-2");
    delay(200);

    startOutgoingCallForButton("+919685168488", call1);

    lcd.clear();
    lcd.print("CALL DISCONNECT");
    lcd.setCursor(0,1);
    delay(1500); 
  }
  else if((digitalRead(call2)==0))
  {
    lcd.clear();
    lcd.print("CALLING ON......");
    lcd.setCursor(0,1);
    lcd.print(" BASE STATION");
    delay(200);

    startOutgoingCallForButton("+916263211405", call2);

    lcd.clear();
    lcd.print("CALL DISCONNECT");
    lcd.setCursor(0,1);
    delay(1500); 
  }
  else if(digitalRead(callRX)==0 && (calltemp)==0)
  {
    calltemp=1;  
    gsm.println("ATA");
    lcd.clear();
    lcd.print("CALL CONNECTED");
    lcd.setCursor(0,1);
    delay(1500); 
  }
  else if(digitalRead(callRX)==0 && (calltemp)==1)
  {
    calltemp=0;  
    gsm.println("ATH");
    lcd.clear();
    lcd.print("CALL DISCONNECT");
    lcd.setCursor(0,1);
    delay(1500); 
  }
  else if(digitalRead(RFRX)==0)
  {
    temp=0;
    digitalWrite(relay,1);
    lcd.clear();
    lcd.print("  RF SIGNAL");
    lcd.setCursor(0,1);
    lcd.print(" AVAILABLE ");
    delay(1000);
  }
  else if(digitalRead(RFRX)==1)
  {
    digitalWrite(relay,0);
    lcd.clear();
    lcd.print("RF SIGNAL NOT");
    lcd.setCursor(0,1);
    lcd.print(" AVAILABLE ");
    delay(1000);
    if (temp==0)
    {
      sos2();
      temp=1;
    }
  }

  lcd.clear();
  lcd.print("SYSTEM ACTIVE");
  lcd.setCursor(0,1);
  digitalWrite(RFTX,1);
  delay(1000);
  digitalWrite(RFTX,0);
  delay(1000);
}

// ----------------- GPS routines (kept from your original) -------------
void gpsEvent()
{
  gpsString="";
  while(1)
  {
   while (Serial.available()>0)
   {
    char inChar = (char)Serial.read();
    gpsString+= inChar;
    i++;
    Serial.print(inChar);
     if (i < 7)
     {
      if(gpsString[i-1] != test[i-1])
      {
        i=0;
        gpsString="";
      }
     }
    if(inChar=='\r')
    {
     if(i>65)
     {
       gps_status=1;
       break;
     }
     else
     {
       i=0;
     }
    }
  }
   if(gps_status)
    break;
  }
}

void get_gps()
{
  lcd.clear();
  lcd.print("Getting GPS Data");
  lcd.setCursor(0,1);
  lcd.print("Please Wait.....");
  gps_status=0;
  int x=0;
  while(gps_status==0)
  {
    gpsEvent();
    int str_lenth=i;
    coordinate2dec();
    i=0;x=0;
    str_lenth=0;
  }
}

void show_coordinate()
{
  lcd.clear();
  lcd.print("Lat:");
  lcd.print(latitude, 6);
  lcd.setCursor(0,1);
  lcd.print("Log:");
  lcd.print(logitude, 6);
  Serial.print("Latitude:");
  Serial.println(latitude, 6);
  Serial.print("Longitude:");
  Serial.println(logitude, 6);
  Serial.print("Speed(in knots)=");
  Serial.println(Speed);
  delay(2000);
  lcd.clear();
  lcd.print("Speed(Knots):");
  lcd.setCursor(0,1);
  lcd.print(Speed);
}

void coordinate2dec()
{
  String lat_degree="";
  for(i=19;i<=20;i++) lat_degree+=gpsString[i];
      
  String lat_minut="";
  for(i=21;i<=27;i++) lat_minut+=gpsString[i];

  String log_degree="";
  for(i=32;i<=34;i++) log_degree+=gpsString[i];

  String log_minut="";
  for(i=35;i<=42;i++) log_minut+=gpsString[i];

  Speed="";
  for(i=45;i<48;i++) Speed+=gpsString[i];

  float minut= lat_minut.toFloat();
  minut=minut/60;
  float degree=lat_degree.toFloat();
  latitude=degree+minut;

  minut= log_minut.toFloat();
  minut=minut/60;
  degree=log_degree.toFloat();
  logitude=degree+minut;
}

// ----------------- SMS / SOS routines (kept but made sos1 robust) ------
void sms1()
{
  gsm.println("AT");
  delay(500);
  serialPrint();
  gsm.println("AT+CMGF=1");
  delay(500);
  serialPrint();
  gsm.print("AT+CMGS=");
  gsm.print('"');
  gsm.print("6263211405");
  gsm.println('"');
  delay(500);
  serialPrint();

  gsm.print("ROGER-1 CURRENT LOCATION:,");
  gsm.print("Latitude:");
  gsm.println(latitude, 6);
  delay(500);
  serialPrint();

  gsm.print("logitude:");
  gsm.println(logitude, 6);
  delay(500);
  serialPrint();

  gsm.print("http://maps.google.com/maps?&z=15&mrt=yp&t=k&q=");
  gsm.print(latitude, 8);
  gsm.print("+");
  gsm.print(logitude, 8);
  gsm.write(26);
  delay(2000);
  serialPrint();
}

void sos1()
{
  // Robust SOS: wait for '>' prompt before sending body (timeout)
  gsm.println("AT");
  delay(300);
  serialPrint();
  gsm.println("AT+CMGF=1");
  delay(300);
  serialPrint();

  gsm.print("AT+CMGS=");
  gsm.print('"');
  gsm.print("6263211405");
  gsm.println('"');

  // wait for '>' prompt up to 2 seconds, but keep reading & printing modem bytes
  unsigned long start = millis();
  bool gotPrompt = false;
  while (millis() - start < 2000UL) {
    if (gsm.available()) {
      if (gsm.find((char*)">")) { gotPrompt = true; break; }
      // echo anything else to Serial
      serialPrint();
    }
    delay(10);
  }

  String msg = "SOS! ROGER-1 need help.\n";
  msg += "Lat:";
  msg += String(latitude, 6);
  msg += "\nLon:";
  msg += String(logitude, 6);
  msg += "\nhttp://maps.google.com/maps?&z=15&mrt=yp&t=k&q=";
  msg += String(latitude,6);
  msg += "+";
  msg += String(logitude,6);

  if (!gotPrompt) {
    // prefix note if prompt not received
    msg = "[NO PROMPT]" + msg;
  }

  gsm.print(msg);
  gsm.write(26); // CTRL+Z
  delay(2000);
  serialPrint();
}

void sos2()
{
  gsm.println("AT");
  delay(500);
  serialPrint();
  gsm.println("AT+CMGF=1");
  delay(500);
  serialPrint();
  gsm.print("AT+CMGS=");
  gsm.print('"');
  gsm.print("6263211405");
  gsm.println('"');
  delay(500);
  serialPrint();

  gsm.print("ROGER-1 ,RADIO SIGNAL LOST LAST LOCATION IS,");
  gsm.print("Lat:");
  gsm.println(latitude, 6);
  delay(500);
  serialPrint();

  gsm.print("Lon:");
  gsm.println(logitude, 6);
  delay(500);
  serialPrint();

  gsm.print("http://maps.google.com/maps?&z=15&mrt=yp&t=k&q=");
  gsm.print(latitude, 8);
  gsm.print("+");
  gsm.print(logitude, 8);
  gsm.write(26);
  delay(2000);
  serialPrint();
}

// ----------------- Serial handlers & call detection --------------------
void serialEvent() 
{
  while(gsm.available()) 
  {
    if(gsm.find(locTag))   // locTag defined as mutable char[]
    {
      digitalWrite(buzz, HIGH);
      delay(1000);
      digitalWrite(buzz, LOW);
      TRI();
      gsm.print("");
    } else {
      // if not matching, break to let dumpGsmToSerial handle content
      break;
    }
  }
}

void call() 
{
  while(gsm.available()) 
  {
    if(gsm.find(ringTag))   // ringTag defined
    {
      digitalWrite(buzz, HIGH);
      delay(1000);
      digitalWrite(buzz, LOW);
      TRI2();
      gsm.print("");
    }
    else
    {
      calling=0;
      break;
    }
  }
}

// ----------------- TRI / TRI2 (kept) -----------------------------------
void TRI()
{
  lcd.clear();
  lcd.print("SEND LOCATION");
  lcd.setCursor(0,1);
  lcd.print("FOR BASE STA");
  delay(1500);
  if (GP==1) { get_gps(); show_coordinate(); }  
  lcd.clear();
  lcd.print("Sending SMS ");
  sms1();
  delay(1000);
  lcd.clear();
  lcd.print("Sending SMS.... ");
  delay(1000);
  lcd.clear();
  lcd.print("System Ready");
}

void TRI2()
{
  lcd.clear();
  lcd.print("call recieving");
  lcd.setCursor(0,1);
  lcd.print("calling.......");
  for (pos = 0; pos <= 30; pos += 1) 
  { 
    digitalWrite(buzz,1); 
    delay(250);
    digitalWrite(buzz,0);
    delay(250);

    if(digitalRead(callRX)==0)
    {
      pos=30;
      gsm.println("ATA");
      lcd.clear();
      lcd.print("CALL CONNECTED");
      lcd.setCursor(0,1);
      delay(1500); 
    }
    else if(digitalRead(call1)==0)
    {
      pos=30; 
      gsm.println("ATH");
      lcd.clear();
      lcd.print("CALL DISCONNECT");
      lcd.setCursor(0,1);
      delay(1500); 
    }
  }
}

// ----------------- Serial print helper --------------------------------
void serialPrint()
{
  while (gsm.available() > 0)
  {
    Serial.print((char)gsm.read());
  }
}
