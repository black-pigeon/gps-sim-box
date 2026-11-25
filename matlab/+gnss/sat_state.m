function state = sat_state(e,t)
%SAT_STATE GPS broadcast ECEF orbit and clock at the supplied GPST.
% IS-GPS-200N broadcast equations. Ephemeris age is checked before any wrap.
mu=3.986005e14; omega=7.2921151467e-5;
required={'week','toe','toc_week','toc','m0','deltan','ecc','sqrta', ...
    'aop','cus','cuc','crs','crc','inc0','idot','cis','cic','omg0','omgdot', ...
    'af0','af1','af2','tgd'};
for k=1:numel(required)
    key=required{k};
    if ~isfield(e,key) || ~isscalar(e.(key)) || ~isreal(e.(key)) || ~isfinite(e.(key))
        error('gnss:Ephemeris','Missing or invalid field: %s',key);
    end
end
if e.sqrta<=0 || e.ecc<0 || e.ecc>=1
    error('gnss:Ephemeris','Invalid semi-major axis or eccentricity');
end
t=gnss.gps_time(t.week,t.tow);
tk=(t.week-e.week)*604800+t.tow-e.toe;
tc=(t.week-e.toc_week)*604800+t.tow-e.toc;
if abs(tk)>7200 || abs(tc)>7200
    error('gnss:EphemerisAge','Ephemeris exceeds the initial +/-2 hour policy');
end
a=e.sqrta^2; n=sqrt(mu/a^3)+e.deltan;
m=e.m0+n*tk; E=m;
converged=false;
for k=1:30
    step=(E-e.ecc*sin(E)-m)/(1-e.ecc*cos(E));
    E=E-step;
    if abs(step)<1e-14,converged=true;break;end
end
if ~converged,error('gnss:KeplerConvergence','Kepler solve did not converge');end
den=1-e.ecc*cos(E); Edot=n/den;
phi=atan2(sqrt(1-e.ecc^2)*sin(E),cos(E)-e.ecc)+e.aop;
phidot=sqrt(1-e.ecc^2)*Edot/den;
c2=cos(2*phi); s2=sin(2*phi);
u=phi+e.cuc*c2+e.cus*s2;
r=a*den+e.crc*c2+e.crs*s2;
inc=e.inc0+e.idot*tk+e.cic*c2+e.cis*s2;
udot=phidot*(1+2*(e.cus*c2-e.cuc*s2));
rdot=a*e.ecc*sin(E)*Edot+2*phidot*(e.crs*c2-e.crc*s2);
idot=e.idot+2*phidot*(e.cis*c2-e.cic*s2);
node=e.omg0+(e.omgdot-omega)*tk-omega*e.toe;
node_dot=e.omgdot-omega;
x=r*cos(u); y=r*sin(u);
xdot=rdot*cos(u)-y*udot; ydot=rdot*sin(u)+x*udot;
cn=cos(node); sn=sin(node); ci=cos(inc); si=sin(inc);
p=[x*cn-y*ci*sn; x*sn+y*ci*cn; y*si];
tmp=ydot*ci-y*si*idot;
v=[xdot*cn-tmp*sn-node_dot*p(2); ...
   xdot*sn+tmp*cn+node_dot*p(1); ydot*si+y*ci*idot];
rel=-4.442807633e-10*e.ecc*e.sqrta*sin(E);
clock=e.af0+e.af1*tc+e.af2*tc^2+rel-e.tgd;
% Include relativistic drift in our own derivative, unlike the reference's
% polynomial-only clock rate. Only its clock offset is cross-compared.
drift=e.af1+2*e.af2*tc-4.442807633e-10*e.ecc*e.sqrta*cos(E)*Edot;
state=struct('position_m',p,'velocity_mps',v,'clock_s',clock, ...
    'clock_drift_sps',drift,'time',t);
end
