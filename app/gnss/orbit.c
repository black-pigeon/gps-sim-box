#include <math.h>
#include "gnss_orbit.h"
#include "navigation_internal.h"
int gnss_gps_time_add(gnss_gps_time t,double seconds,gnss_gps_time *out,gnss_error *error)
{
    if(!out || !gnss_time_valid(t) || !isfinite(seconds) || fabs(seconds)>604800.*1000000)
        return gnss_fail(error,GNSS_E_ARGUMENT,0,"Invalid GPST addition");
    double tow=t.tow+seconds,shift=floor(tow/604800.),week=t.week+shift;
    if(week<0 || week>1000000) return gnss_fail(error,GNSS_E_RANGE,0,"GPST addition out of range");
    gnss_gps_time result={(int32_t)week,tow-shift*604800.};
    if(!gnss_time_valid(result)) return gnss_fail(error,GNSS_E_RANGE,0,"GPST addition lost precision");
    *out=result;return gnss_fail(error,0,0,"");
}
int gnss_satellite_state_at(const gnss_ephemeris *e,gnss_gps_time t,gnss_satellite_state *out,gnss_error *error)
{
    if(!e || !out) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing satellite input/output");
    gnss_ephemeris checked;int rc=gnss_eph_quantize(e,&checked,error);
    if(rc || (rc=gnss_eph_age(e,t,error))) return rc;
    double tk=gnss_time_delta(t,(gnss_gps_time){e->week,e->toe});
    double tc=gnss_time_delta(t,(gnss_gps_time){e->toc_week,e->toc});
    const double omega=7.2921151467e-5;
    double a=e->sqrta*e->sqrta,n=sqrt(3.986005e14/(a*a*a))+e->deltan,m=e->m0+n*tk,E=m;
    int converged=0;
    for(int k=0;k<30;++k) {
        double step=(E-e->ecc*sin(E)-m)/(1-e->ecc*cos(E));E-=step;
        if(fabs(step)<1e-14) {converged=1;break;}
    }
    if(!converged) return gnss_fail(error,GNSS_E_RANGE,0,"Kepler solve failed");
    double den=1-e->ecc*cos(E),edot=n/den,sq=sqrt(1-e->ecc*e->ecc);
    double phi=atan2(sq*sin(E),cos(E)-e->ecc)+e->aop,phidot=sq*edot/den;
    double c2=cos(2*phi),s2=sin(2*phi);
    double u=phi+e->cuc*c2+e->cus*s2,r=a*den+e->crc*c2+e->crs*s2;
    double inc=e->inc0+e->idot*tk+e->cic*c2+e->cis*s2;
    double udot=phidot*(1+2*(e->cus*c2-e->cuc*s2));
    double rdot=a*e->ecc*sin(E)*edot+2*phidot*(e->crs*c2-e->crc*s2);
    double idot=e->idot+2*phidot*(e->cis*c2-e->cic*s2);
    double node=e->omg0+(e->omgdot-omega)*tk-omega*e->toe,node_dot=e->omgdot-omega;
    double x=r*cos(u),y=r*sin(u),xdot=rdot*cos(u)-y*udot,ydot=rdot*sin(u)+x*udot;
    double cn=cos(node),sn=sin(node),ci=cos(inc),si=sin(inc),tmp=ydot*ci-y*si*idot;
    gnss_satellite_state state;
    state.position_m[0]=x*cn-y*ci*sn;state.position_m[1]=x*sn+y*ci*cn;state.position_m[2]=y*si;
    state.velocity_mps[0]=xdot*cn-tmp*sn-node_dot*state.position_m[1];
    state.velocity_mps[1]=xdot*sn+tmp*cn+node_dot*state.position_m[0];
    state.velocity_mps[2]=ydot*si+y*ci*idot;
    double relativity=-4.442807633e-10*e->ecc*e->sqrta;
    state.clock_s=e->af0+e->af1*tc+e->af2*tc*tc+relativity*sin(E)-e->tgd;
    state.clock_drift_sps=e->af1+2*e->af2*tc+relativity*cos(E)*edot;
    *out=state;return gnss_fail(error,0,0,"");
}
static int solve(const gnss_ephemeris *e,gnss_gps_time t,const double rx[3],gnss_range_result *out,gnss_error *error)
{
    const double c=299792458.,omega=7.2921151467e-5;double tau=.075;
    gnss_range_result r={0};gnss_satellite_state state;int converged=0,rc;
    for(int k=0;k<12;++k) {
        if((rc=gnss_gps_time_add(t,-tau,&r.transmit_time,error))
           || (rc=gnss_satellite_state_at(e,r.transmit_time,&state,error))) return rc;
        double a=omega*tau,ca=cos(a),sa=sin(a);
        r.satellite_rx_frame_m[0]=ca*state.position_m[0]+sa*state.position_m[1];
        r.satellite_rx_frame_m[1]=-sa*state.position_m[0]+ca*state.position_m[1];
        r.satellite_rx_frame_m[2]=state.position_m[2];
        double dx=r.satellite_rx_frame_m[0]-rx[0],dy=r.satellite_rx_frame_m[1]-rx[1],dz=r.satellite_rx_frame_m[2]-rx[2];
        r.geometric_m=hypot(hypot(dx,dy),dz);double next=r.geometric_m/c;
        if(fabs(next-tau)<1e-13) {converged=1;break;}
        tau=next;
    }
    if(!converged) return gnss_fail(error,GNSS_E_RANGE,0,"Light-time solve failed");
    r.satellite_clock_s=state.clock_s;r.pseudorange_m=r.geometric_m-c*state.clock_s;
    if((rc=gnss_gps_time_add(r.transmit_time,state.clock_s,&r.signal_time,error))) return rc;
    *out=r;return 0;
}
int gnss_range_at(const gnss_ephemeris *e,gnss_gps_time t,const double rx[3],const double velocity[3],gnss_range_result *out,gnss_error *error)
{
    if(!e || !rx || !velocity || !out) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing range input/output");
    double norm=0;
    for(int k=0;k<3;++k) {
        if(!isfinite(rx[k]) || !isfinite(velocity[k])) return gnss_fail(error,GNSS_E_RANGE,0,"Nonfinite receiver state");
        norm+=rx[k]*rx[k];
    }
    if(!isfinite(norm) || norm>1e20) return gnss_fail(error,GNSS_E_RANGE,0,"Receiver outside supported range");
    gnss_range_result r,before,after;int rc=solve(e,t,rx,&r,error);if(rc) return rc;
    const double delta=.01;double a[3],b[3];gnss_gps_time earlier,later;
    for(int k=0;k<3;++k) {a[k]=rx[k]-velocity[k]*delta;b[k]=rx[k]+velocity[k]*delta;}
    if((rc=gnss_gps_time_add(t,-delta,&earlier,error)) || (rc=gnss_gps_time_add(t,delta,&later,error))
       || (rc=solve(e,earlier,a,&before,error)) || (rc=solve(e,later,b,&after,error))) return rc;
    r.pseudorange_rate_mps=(after.pseudorange_m-before.pseudorange_m)/(2*delta);
    r.doppler_hz=-r.pseudorange_rate_mps*1575.42e6/299792458.;r.code_hz=1.023e6+r.doppler_hz/1540;
    if(!isfinite(r.code_hz) || r.code_hz<=0) return gnss_fail(error,GNSS_E_RANGE,0,"Invalid computed code rate");
    *out=r;return gnss_fail(error,0,0,"");
}
