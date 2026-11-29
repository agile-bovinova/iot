#include "Mlx90614Reader.h"

Mlx90614Reader::Mlx90614Reader()
  : mlx() {}

bool Mlx90614Reader::begin() {
  Wire.begin(21, 22);
  Wire.setClock(100000);  // MLX90614 funciona mejor a 100kHz

  if (!mlx.begin()) {
    Serial.println(F("ERROR: MLX90614 no encontrado. Revisa SDA=21, SCL=22, 3V3 y GND."));
    return false;
  }

  Serial.println(F("MLX90614 inicializado correctamente"));
  return true;
}

double Mlx90614Reader::readAmbientTemp() {
  return mlx.readAmbientTempC();
}

double Mlx90614Reader::readObjectTemp() {
  double temp = mlx.readObjectTempC();

  if (isnan(temp) || temp < 5.0 || temp > 60.0) {
    return -1.0;
  }
  return temp;
}

void Mlx90614Reader::printOnce() {
  double tempAmbiente = readAmbientTemp();
  double tempObjeto   = readObjectTemp();

  Serial.print(F("Temp ambiente: "));
  Serial.print(tempAmbiente, 1);
  Serial.print(F(" C  |  Temp objeto: "));
  if (tempObjeto > 0) {
    Serial.print(tempObjeto, 1);
    Serial.println(F(" C"));
  } else {
    Serial.println(F("-- (acerca el sensor)"));
  }
}
