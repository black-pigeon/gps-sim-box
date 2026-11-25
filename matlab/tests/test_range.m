function test_range()
% Circular equatorial orbit has an independent closed-form rotation check.
e=struct('week',2200,'toe',0,'toc_week',2200,'toc',0,'m0',0, ...
    'deltan',0,'ecc',0,'sqrta',sqrt(26560000),'aop',0,'cus',0,'cuc',0, ...
    'crs',0,'crc',0,'inc0',0,'idot',0,'cis',0,'cic',0,'omg0',0, ...
    'omgdot',0,'af0',0,'af1',0,'af2',0,'tgd',0);
t=gnss.gps_time(2200,0); receiver=[6378137;0;0];
r=gnss.range_model(e,t,receiver,[0;0;0]);
assert(r.geometric_m>20181863 && r.geometric_m<20181864);
n=sqrt(3.986005e14/26560000^3); tau=r.geometric_m/299792458;
want=26560000*[cos(n*tau);-sin(n*tau);0];
assert(norm(r.satellite_rx_frame_m-want)<1e-4,'Incorrect Earth rotation or light time');
assert(abs(r.pseudorange_m-r.geometric_m)<1e-8);
e.af0=1e-4;
rclock=gnss.range_model(e,t,receiver,[0;0;0]);
assert(abs(rclock.pseudorange_m-r.pseudorange_m+29979.2458)<1e-5);
assert(abs(rclock.signal_time.tow-r.transmit_time.tow-1e-4)<1e-9);
e.af0=0;
later=gnss.range_model(e,gnss.gps_time(2200,100),receiver,[0;0;0]);
assert(later.pseudorange_rate_mps>0 && later.doppler_hz<0,'Receding satellite Doppler sign');
fprintf('Light time, Earth rotation, satellite clock and Doppler tests passed\n');
end
