# Teknofest-Repo

1. Gerekli pip install ları yap 
2. python3 bounding_test ile çalıştır
3. g++ receiver.cpp -o receiver -lrt ile receiverı compile et
4. ./receiver ile okunan verileri gör
5. Ya da qt ile alinan goruntuye eris
6. cd qt &&cmake ..
7. make
8. ./BalloonTracker

Ayrıca iletişim sadece linux ve macOS'de çalışıyor windowsta çalıştırmak istersek kodun farklı şekilde yazılması lazım

Yeni eklenenler ve notlar:
1. Semaphorelar ile veri yazilmasi bitmeden veri okunmasinin onune gecildi
2. Pythion scriptte kameradan alinan veri shared memory araciligiyla qt cpp koduna verildi orada goruntu olarak verildi

Yapilacaklar:
1. Farkli komutlar icin buttonlar
2. Model gelistirilecek
3. Gelen balon verisi gorsel olarak yansitilacak 

Dusunulecekler:
1. Niye QT cpp
2. Detection pythonda cppda tracking

